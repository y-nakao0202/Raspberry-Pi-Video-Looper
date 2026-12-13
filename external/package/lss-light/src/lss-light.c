/*
 * lss-light: light a WS2812B LED ring and an LED tape in the colour of
 * the video. Either can be left out.
 *
 * Several times a second, take a small snapshot of the display (with the
 * video, as the GPU puts it on the screen), average its colour, and fade
 * the LEDs to it. All the LEDs, ring and tape, show the same colour.
 *
 * The LED data goes out through PWM and DMA (the rpi_ws281x library):
 * the ring on GPIO18 (PWM channel 0), the tape on GPIO13 (PWM channel 1).
 * The PWM clock does not change with the CPU or GPU speed, so the
 * ondemand governor does not upset the LED timing.
 *
 *   lss-light [-n leds] [-t leds] [-o order] [-b brightness] [-l limit]
 *     -n  number of LEDs on the ring, 0 for none (default 40)
 *     -t  number of LEDs on the tape, 0 for none (default 0)
 *     -o  colour order of the tape: grb, rgb, brg, bgr, gbr or rbg
 *         (default grb, as on the WS2812B)
 *     -b  brightness, 1-100 % (default 100)
 *     -l  current limit for all the LEDs together, ring and tape,
 *         in mA (default 1000)
 *
 * The LEDs cannot tell whether they are there: one that is not there
 * just gets data that no one reads, and the limit still counts it.
 *
 * On SIGTERM or SIGINT the LEDs are turned off before exiting.
 */

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/resource.h>

#include <bcm_host.h>
#include <ws2811.h>

#define RING_GPIO       18      /* PWM channel 0, header pin 12 */
#define TAPE_GPIO       13      /* PWM channel 1, header pin 33 */
#define DMA_CHANNEL     10

#define RING            0
#define TAPE            1

/* The GPU scales the whole display down to this size. The width is a
 * multiple of 16, as the GPU wants for the row length. */
#define SNAP_W          32
#define SNAP_H          64
#define SNAP_PITCH      (SNAP_W * 3)

/* 30 LED updates a second, a snapshot every 3rd: 10 a second */
#define FRAME_NS        33333333L
#define SNAP_EVERY      3

/* Share of the way to the new colour per update. About 0.2 s to get
 * most of the way: no flicker, but a scene change still shows. */
#define FADE            0.18f

/* Video is gamma encoded, LED brightness is linear */
#define GAMMA           2.2f

/* A WS2812B draws about 20 mA per colour at full brightness */
#define MA_PER_COLOUR   20.0f

static volatile sig_atomic_t stopping;

static void on_signal(int sig)
{
    (void)sig;
    stopping = 1;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lss-light [-n leds] [-t leds] [-o order]"
            " [-b brightness] [-l limit]\n"
            "  -n  number of LEDs on the ring, 0 for none (default 40)\n"
            "  -t  number of LEDs on the tape, 0 for none (default 0)\n"
            "  -o  colour order of the tape: grb, rgb, brg, bgr, gbr, rbg"
            " (default grb)\n"
            "  -b  brightness, 1-100 %% (default 100)\n"
            "  -l  current limit for all the LEDs, in mA (default 1000)\n");
    exit(2);
}

static const struct {
    const char *name;
    int strip_type;
} orders[] = {
    { "grb", WS2811_STRIP_GRB },
    { "rgb", WS2811_STRIP_RGB },
    { "brg", WS2811_STRIP_BRG },
    { "bgr", WS2811_STRIP_BGR },
    { "gbr", WS2811_STRIP_GBR },
    { "rbg", WS2811_STRIP_RBG },
};

static int strip_type(const char *name)
{
    size_t i;

    for (i = 0; i < sizeof(orders) / sizeof(orders[0]); i++)
        if (!strcmp(name, orders[i].name))
            return orders[i].strip_type;

    usage();
    return 0;
}

static int number(const char *s, int min, int max)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);

    if (errno || end == s || *end || v < min || v > max)
        usage();

    return (int)v;
}

static void add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;

    while (t->tv_nsec >= 1000000000L) {
        t->tv_nsec -= 1000000000L;
        t->tv_sec++;
    }
}

static int before(const struct timespec *a, const struct timespec *b)
{
    if (a->tv_sec != b->tv_sec)
        return a->tv_sec < b->tv_sec;

    return a->tv_nsec < b->tv_nsec;
}

struct snapshot {
    DISPMANX_DISPLAY_HANDLE_T display;
    DISPMANX_RESOURCE_HANDLE_T resource;
    VC_RECT_T rect;
    uint8_t pixels[SNAP_PITCH * SNAP_H];
    float linear[256];
};

static void snapshot_close(struct snapshot *s)
{
    if (s->resource) {
        vc_dispmanx_resource_delete(s->resource);
        s->resource = 0;
    }

    if (s->display) {
        vc_dispmanx_display_close(s->display);
        s->display = 0;
    }
}

static int snapshot_open(struct snapshot *s)
{
    uint32_t image;

    s->display = vc_dispmanx_display_open(0);
    if (!s->display)
        return -1;

    s->resource = vc_dispmanx_resource_create(VC_IMAGE_RGB888,
                                              SNAP_W, SNAP_H, &image);
    if (!s->resource) {
        snapshot_close(s);
        return -1;
    }

    vc_dispmanx_rect_set(&s->rect, 0, 0, SNAP_W, SNAP_H);
    return 0;
}

/* Average colour of the display, in linear light 0..1. Returns -1, and
 * leaves rgb alone, if no snapshot could be taken. */
static int snapshot_colour(struct snapshot *s, float rgb[3])
{
    float sum[3] = { 0, 0, 0 };
    int x, y, c;

    if (!s->display && snapshot_open(s) < 0)
        return -1;

    if (vc_dispmanx_snapshot(s->display, s->resource, DISPMANX_NO_ROTATE) ||
        vc_dispmanx_resource_read_data(s->resource, &s->rect,
                                       s->pixels, SNAP_PITCH)) {
        /* The display may have gone: open it again next time */
        snapshot_close(s);
        return -1;
    }

    for (y = 0; y < SNAP_H; y++) {
        const uint8_t *p = s->pixels + y * SNAP_PITCH;

        for (x = 0; x < SNAP_W; x++, p += 3)
            for (c = 0; c < 3; c++)
                sum[c] += s->linear[p[c]];
    }

    for (c = 0; c < 3; c++)
        rgb[c] = sum[c] / (SNAP_W * SNAP_H);

    return 0;
}

/* Show one colour (linear 0..1) on all the LEDs, at the brightness, and
 * dimmed further if the LEDs, ring and tape together, would draw more
 * than limit_ma. */
static int show(ws2811_t *leds, const float rgb[3], int brightness,
                int limit_ma)
{
    int count = leds->channel[RING].count + leds->channel[TAPE].count;
    ws2811_led_t colour;
    float v[3], ma;
    uint8_t out[3];
    int c, ch, i;

    for (c = 0; c < 3; c++)
        v[c] = rgb[c] * 255.0f * brightness / 100.0f;

    ma = (v[0] + v[1] + v[2]) / 255.0f * MA_PER_COLOUR * count;
    if (ma > limit_ma)
        for (c = 0; c < 3; c++)
            v[c] *= limit_ma / ma;

    for (c = 0; c < 3; c++) {
        /* Round down: never above the limit */
        int n = (int)v[c];

        out[c] = n < 0 ? 0 : n > 255 ? 255 : n;
    }

    /* The library puts the colours in each strip's own order */
    colour = (ws2811_led_t)out[0] << 16 | (ws2811_led_t)out[1] << 8 | out[2];

    for (ch = RING; ch <= TAPE; ch++)
        for (i = 0; i < leds->channel[ch].count; i++)
            leds->channel[ch].leds[i] = colour;

    return ws2811_render(leds) == WS2811_SUCCESS ? 0 : -1;
}

int main(int argc, char **argv)
{
    static struct snapshot snap;
    ws2811_t leds;
    ws2811_return_t ret;
    struct sigaction sa;
    struct timespec next, now;
    float target[3] = { 0, 0, 0 };
    float shown[3] = { 0, 0, 0 };
    int ring = 40, tape = 0, tape_type = WS2811_STRIP_GRB;
    const char *tape_order = "grb";
    int brightness = 100, limit_ma = 1000;
    int frame = 0, opt, c, i;

    while ((opt = getopt(argc, argv, "n:t:o:b:l:")) != -1) {
        switch (opt) {
        case 'n': ring = number(optarg, 0, 1000); break;
        case 't': tape = number(optarg, 0, 1000); break;
        case 'o':
            tape_type = strip_type(optarg);
            tape_order = optarg;
            break;
        case 'b': brightness = number(optarg, 1, 100); break;
        case 'l': limit_ma = number(optarg, 1, 100000); break;
        default: usage();
        }
    }

    if (optind != argc)
        usage();

    if (!ring && !tape) {
        fprintf(stderr, "lss-light: no LEDs\n");
        return 0;
    }

    memset(&leds, 0, sizeof(leds));
    leds.freq = WS2811_TARGET_FREQ;
    leds.dmanum = DMA_CHANNEL;

    /* A pin with no LEDs is left alone. The library takes a tape on
     * channel 1 with nothing on channel 0. */
    if (ring) {
        leds.channel[RING].gpionum = RING_GPIO;
        leds.channel[RING].count = ring;
        leds.channel[RING].strip_type = WS2812_STRIP;
        leds.channel[RING].brightness = 255;
    }

    if (tape) {
        leds.channel[TAPE].gpionum = TAPE_GPIO;
        leds.channel[TAPE].count = tape;
        leds.channel[TAPE].strip_type = tape_type;
        leds.channel[TAPE].brightness = 255;
    }

    ret = ws2811_init(&leds);
    if (ret != WS2811_SUCCESS) {
        fprintf(stderr, "lss-light: LEDs: %s\n",
                ws2811_get_return_t_str(ret));
        return 1;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    /* The video comes first */
    setpriority(PRIO_PROCESS, 0, 10);

    for (i = 0; i < 256; i++)
        snap.linear[i] = powf(i / 255.0f, GAMMA);

    bcm_host_init();

    fprintf(stderr, "lss-light: ring %d LEDs, tape %d LEDs (%s),"
            " brightness %d%%, limit %d mA\n",
            ring, tape, tape_order, brightness, limit_ma);

    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!stopping) {
        if (frame++ % SNAP_EVERY == 0)
            snapshot_colour(&snap, target);

        for (c = 0; c < 3; c++)
            shown[c] += (target[c] - shown[c]) * FADE;

        if (show(&leds, shown, brightness, limit_ma) < 0) {
            fprintf(stderr, "lss-light: could not update the LEDs\n");
            break;
        }

        add_ns(&next, FRAME_NS);

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (before(&next, &now)) {
            /* Fell behind (the video comes first): do not catch up */
            next = now;
            continue;
        }

        while (!stopping &&
               clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                               &next, NULL) == EINTR)
            ;
    }

    /* Turn the LEDs off */
    for (i = RING; i <= TAPE; i++)
        memset(leds.channel[i].leds, 0,
               sizeof(ws2811_led_t) * leds.channel[i].count);
    ws2811_render(&leds);
    ws2811_wait(&leds);
    ws2811_fini(&leds);

    snapshot_close(&snap);
    bcm_host_deinit();

    return 0;
}
