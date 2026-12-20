/*
 * lss-light: light a WS2812B LED ring and an LED tape. Each shows the
 * colour of the video, a fixed colour, a turning rainbow, or nothing, at
 * its own brightness and colour balance. Either can be left out.
 *
 * For the colour of the video, take a small snapshot of the display
 * several times a second (with the video, as the GPU puts it on the
 * screen) and average the colour of each strip's part of it: a band
 * across the screen, given in % of its height from the top. All the
 * LEDs of a strip show the same colour, and fade to a new one.
 *
 * The LED data goes out through PWM and DMA (the rpi_ws281x library):
 * the ring on GPIO18 (PWM channel 0), the tape on GPIO13 (PWM channel 1).
 * The PWM clock does not change with the CPU or GPU speed, so the
 * ondemand governor does not upset the LED timing.
 *
 *   lss-light [options]
 *     -n leds     LEDs on the ring, 0 for none (default 40)
 *     -c colour   colour of the ring: video, rainbow, off, or a colour
 *                 code RRGGBB (default video)
 *     -b percent  brightness of the ring, 1-100 (default 100)
 *     -a from-to  part of the screen the ring takes the video's colour
 *                 from: % of the height, from the top (default 0-100,
 *                 the whole screen)
 *     -w r,g,b    colour balance of the ring: red, green and blue, each
 *                 in %, 0-100 (default 100,100,100)
 *     -t leds     LEDs on the tape, 0 for none (default 0)
 *     -C colour   colour of the tape, as -c (default video)
 *     -B percent  brightness of the tape, 1-100 (default 100)
 *     -A from-to  part of the screen for the tape, as -a
 *     -W r,g,b    colour balance of the tape, as -w
 *     -o order    colour order of the tape: grb, rgb, brg, bgr, gbr or
 *                 rbg (default grb, as on the WS2812B)
 *     -l mA       current limit for all the LEDs together, ring and
 *                 tape (default 1000)
 *     -u fifo     take new settings while running: each line on the fifo
 *                 holds options as above (all but -u), from the defaults,
 *                 as a command line would. The LEDs fade to the new
 *                 colours. A line that cannot be read is left out.
 *
 * A colour code is taken as a colour on the screen: it goes through the
 * same gamma as the video, so that ff8000 is the orange of the video.
 *
 * The rainbow has all the colours once along the strip (round the ring),
 * and turns once every RAINBOW_S seconds, whatever the video shows.
 *
 * The colour balance dims red, green and blue each in its own measure,
 * so that the ring and the tape, whose LEDs differ a little, can be made
 * to show the same white. It counts for every colour, video or fixed.
 *
 * The LEDs cannot tell whether they are there: one that is not there
 * just gets data that no one reads, and the limit still counts it.
 *
 * On SIGTERM or SIGINT the LEDs are turned off before exiting. With
 * nothing to light, the LEDs are turned off and lss-light exits, unless
 * it takes new settings (-u): then it waits for them.
 */

/* ppoll */
#define _GNU_SOURCE

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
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
#define STRIPS          2

/* The most LEDs a strip can have (-n, -t) */
#define MAX_LEDS        1000

/* The GPU scales the whole display down to this size. The width is a
 * multiple of 16, as the GPU wants for the row length. */
#define SNAP_W          32
#define SNAP_H          64
#define SNAP_PITCH      (SNAP_W * 3)

/* 30 LED updates a second, a snapshot every 3rd: 10 a second */
#define FRAME_NS        33333333L
#define SNAP_EVERY      3

/* With no video colour, once the fade is over: one update a second */
#define IDLE_NS         1000000000L

/* Share of the way to the new colour per update. About 0.2 s to get
 * most of the way: no flicker, but a scene change still shows. */
#define FADE            0.18f

/* Below this, in linear light, the fade is over */
#define SETTLED         0.0005f

/* Video is gamma encoded, LED brightness is linear */
#define GAMMA           2.2f

/* A WS2812B draws about 20 mA per colour at full brightness */
#define MA_PER_COLOUR   20.0f

/* The rainbow turns once in this many seconds */
#define RAINBOW_S       5.0

/* Steps of the rainbow, round the colour wheel */
#define WHEEL           1536

/* The longest line of settings on the fifo (-u), and the most words */
#define LINE_MAX_LSS    1024
#define WORDS_MAX       64

enum mode { VIDEO, FIXED, RAINBOW, OFF };

struct strip {
    const char *name;
    int count;
    enum mode mode;
    char colour[8];             /* as given, for the log */
    float fixed[3];             /* FIXED: linear 0..1 */
    int brightness;
    int balance[3];             /* red, green, blue: % */
    int area[2];                /* VIDEO: band of the screen, % from top */
    float video[3];             /* VIDEO: its colour, linear 0..1 */
    float shown[3];             /* linear 0..1, before brightness */
};

/* What the options set */
struct settings {
    struct strip st[STRIPS];
    int tape_type;
    const char *tape_order;     /* for the log */
    int limit_ma;
};

static const struct settings defaults = {
    {
        { "ring", 40, VIDEO, "video", { 0, 0, 0 }, 100, { 100, 100, 100 },
          { 0, 100 }, { 0, 0, 0 }, { 0, 0, 0 } },
        { "tape", 0, VIDEO, "video", { 0, 0, 0 }, 100, { 100, 100, 100 },
          { 0, 100 }, { 0, 0, 0 }, { 0, 0, 0 } },
    },
    WS2811_STRIP_GRB, "grb", 1000
};

static volatile sig_atomic_t stopping;

/* The rainbow: bright, full colours all the way round, red, yellow,
 * green, cyan, blue, magenta. Gamma decoded, as the colours of the
 * video: they look as on a screen. Linear light 0..1. */
static float wheel[WHEEL][3];

static void on_signal(int sig)
{
    (void)sig;
    stopping = 1;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lss-light [-n leds] [-c colour] [-b percent] [-w r,g,b]"
            " [-a from-to]\n"
            "       [-t leds] [-C colour] [-B percent] [-W r,g,b]"
            " [-A from-to] [-o order] [-l mA]\n"
            "       [-u fifo]\n"
            "  -n  LEDs on the ring, 0 for none (default 40)\n"
            "  -c  colour of the ring: video, rainbow, off or RRGGBB"
            " (default video)\n"
            "  -b  brightness of the ring, 1-100 (default 100)\n"
            "  -a  part of the screen for the ring's video colour:"
            " from-to, %% of the height from the top (default 0-100)\n"
            "  -w  colour balance of the ring: red,green,blue in %%, each"
            " 0-100 (default 100,100,100)\n"
            "  -t  LEDs on the tape, 0 for none (default 0)\n"
            "  -C  colour of the tape: video, rainbow, off or RRGGBB"
            " (default video)\n"
            "  -B  brightness of the tape, 1-100 (default 100)\n"
            "  -A  part of the screen for the tape, as -a\n"
            "  -W  colour balance of the tape, as -w\n"
            "  -o  colour order of the tape: grb, rgb, brg, bgr, gbr, rbg"
            " (default grb)\n"
            "  -l  current limit for all the LEDs, in mA (default 1000)\n"
            "  -u  take new settings while running: lines of options"
            " on this fifo\n");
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

/* The settings below fail (-1) on what they cannot read, and leave the
 * strip as it was then, or half set: the caller drops it. */

static int strip_type(const char *name, struct settings *cfg)
{
    size_t i;

    for (i = 0; i < sizeof(orders) / sizeof(orders[0]); i++) {
        if (!strcmp(name, orders[i].name)) {
            cfg->tape_type = orders[i].strip_type;
            cfg->tape_order = orders[i].name;
            return 0;
        }
    }

    return -1;
}

static int number(const char *s, int min, int max, int *out)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);

    if (errno || end == s || *end || v < min || v > max)
        return -1;

    *out = (int)v;
    return 0;
}

/* video, rainbow, off, or a colour code RRGGBB (a # in front is
 * allowed) */
static int colour(struct strip *st, const char *s)
{
    unsigned long code;
    int c;

    if (strlen(s) >= sizeof(st->colour))
        return -1;

    strcpy(st->colour, s);

    if (!strcmp(s, "video")) {
        st->mode = VIDEO;
        return 0;
    }

    if (!strcmp(s, "rainbow")) {
        st->mode = RAINBOW;
        return 0;
    }

    if (!strcmp(s, "off")) {
        st->mode = OFF;
        return 0;
    }

    if (*s == '#')
        s++;

    if (strlen(s) != 6)
        return -1;

    for (c = 0; c < 6; c++)
        if (!isxdigit((unsigned char)s[c]))
            return -1;

    code = strtoul(s, NULL, 16);

    st->mode = FIXED;
    for (c = 0; c < 3; c++)
        st->fixed[c] = powf(((code >> (16 - 8 * c)) & 0xff) / 255.0f,
                            GAMMA);

    return 0;
}

/* from-to: whole numbers, 0 <= from < to <= 100 */
static int area(struct strip *st, const char *s)
{
    char *end;
    long from, to;

    if (!isdigit((unsigned char)*s))
        return -1;

    errno = 0;
    from = strtol(s, &end, 10);
    if (errno || *end != '-' || !isdigit((unsigned char)end[1]))
        return -1;

    to = strtol(end + 1, &end, 10);
    if (errno || *end || from >= to || to > 100)
        return -1;

    st->area[0] = (int)from;
    st->area[1] = (int)to;
    return 0;
}

/* r,g,b: three whole numbers 0-100 */
static int balance(struct strip *st, const char *s)
{
    char *end;
    long v;
    int c;

    for (c = 0; c < 3; c++) {
        if (!isdigit((unsigned char)*s))
            return -1;

        errno = 0;
        v = strtol(s, &end, 10);
        if (errno || v > 100 || *end != (c < 2 ? ',' : '\0'))
            return -1;

        st->balance[c] = (int)v;
        s = end + 1;
    }

    return 0;
}

/* Reads the options in argv into cfg, from the defaults, and the fifo
 * of -u into *fifo; fifo NULL: -u is not allowed. Fails on an option it
 * cannot read. */
static int options(int argc, char **argv, struct settings *cfg,
                   const char **fifo)
{
    struct strip *ring = &cfg->st[RING], *tape = &cfg->st[TAPE];
    int opt, bad;

    *cfg = defaults;

    /* From the first word on, as for a new command line */
    optind = 0;

    while ((opt = getopt(argc, argv, "n:c:b:w:a:t:C:B:W:A:o:l:u:")) != -1) {
        switch (opt) {
        case 'n': bad = number(optarg, 0, MAX_LEDS, &ring->count); break;
        case 'c': bad = colour(ring, optarg); break;
        case 'b': bad = number(optarg, 1, 100, &ring->brightness); break;
        case 'w': bad = balance(ring, optarg); break;
        case 'a': bad = area(ring, optarg); break;
        case 't': bad = number(optarg, 0, MAX_LEDS, &tape->count); break;
        case 'C': bad = colour(tape, optarg); break;
        case 'B': bad = number(optarg, 1, 100, &tape->brightness); break;
        case 'W': bad = balance(tape, optarg); break;
        case 'A': bad = area(tape, optarg); break;
        case 'o': bad = strip_type(optarg, cfg); break;
        case 'l': bad = number(optarg, 1, 100000, &cfg->limit_ma); break;
        case 'u':
            bad = fifo ? 0 : -1;
            if (fifo)
                *fifo = optarg;
            break;
        default: return -1;     /* getopt has said why */
        }

        if (bad) {
            fprintf(stderr, "lss-light: cannot take -%c %s\n", opt, optarg);
            return -1;
        }
    }

    if (optind != argc) {
        fprintf(stderr, "lss-light: cannot take %s\n", argv[optind]);
        return -1;
    }

    return 0;
}

static void make_wheel(void)
{
    int w, c;

    for (w = 0; w < WHEEL; w++) {
        float x = w * 6.0f / WHEEL, f = x - (int)x, rgb[3];

        switch ((int)x) {
        case 0: rgb[0] = 1; rgb[1] = f; rgb[2] = 0; break;
        case 1: rgb[0] = 1 - f; rgb[1] = 1; rgb[2] = 0; break;
        case 2: rgb[0] = 0; rgb[1] = 1; rgb[2] = f; break;
        case 3: rgb[0] = 0; rgb[1] = 1 - f; rgb[2] = 1; break;
        case 4: rgb[0] = f; rgb[1] = 0; rgb[2] = 1; break;
        default: rgb[0] = 1; rgb[1] = 0; rgb[2] = 1 - f; break;
        }

        for (c = 0; c < 3; c++)
            wheel[w][c] = powf(rgb[c], GAMMA);
    }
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

/* Takes a snapshot of the display. Fails if none could be taken. */
static int snapshot_take(struct snapshot *s)
{
    if (!s->display && snapshot_open(s) < 0)
        return -1;

    if (vc_dispmanx_snapshot(s->display, s->resource, DISPMANX_NO_ROTATE) ||
        vc_dispmanx_resource_read_data(s->resource, &s->rect,
                                       s->pixels, SNAP_PITCH)) {
        /* The display may have gone: open it again next time */
        snapshot_close(s);
        return -1;
    }

    return 0;
}

/* Average colour of the band of the snapshot from area[0] to area[1] %
 * of its height, from the top, in linear light 0..1 */
static void snapshot_area(const struct snapshot *s, const int area[2],
                          float rgb[3])
{
    float sum[3] = { 0, 0, 0 };
    int top = area[0] * SNAP_H / 100;
    int bottom = (area[1] * SNAP_H + 99) / 100;
    int x, y, c;

    /* At least a row */
    if (bottom <= top)
        bottom = top + 1;

    for (y = top; y < bottom; y++) {
        const uint8_t *p = s->pixels + y * SNAP_PITCH;

        for (x = 0; x < SNAP_W; x++, p += 3)
            for (c = 0; c < 3; c++)
                sum[c] += s->linear[p[c]];
    }

    for (c = 0; c < 3; c++)
        rgb[c] = sum[c] / (SNAP_W * (bottom - top));
}

/* Show each strip at its brightness and colour balance: in one colour,
 * or in the rainbow, turned by phase (0..1). All dimmed alike if the
 * LEDs, ring and tape together, would draw more than limit_ma. */
static int show(ws2811_t *leds, const struct strip st[STRIPS], int limit_ma,
                float phase)
{
    static float v[STRIPS][MAX_LEDS][3];
    static const float one[3] = { 1, 1, 1 };
    float ma = 0, scale = 1;
    int s, c, i;

    for (s = 0; s < STRIPS; s++) {
        for (i = 0; i < st[s].count; i++) {
            const float *col = one;

            if (st[s].mode == RAINBOW) {
                /* All the colours once along the strip, moving on */
                float h = (float)i / st[s].count - phase;
                int w = (int)((h - floorf(h)) * WHEEL);

                col = wheel[w < WHEEL ? w : WHEEL - 1];
            }

            for (c = 0; c < 3; c++) {
                v[s][i][c] = col[c] * st[s].shown[c] * 255.0f *
                             st[s].brightness / 100.0f *
                             st[s].balance[c] / 100.0f;
                ma += v[s][i][c];
            }
        }
    }

    ma = ma / 255.0f * MA_PER_COLOUR;
    if (ma > limit_ma)
        scale = limit_ma / ma;

    for (s = 0; s < STRIPS; s++) {
        for (i = 0; i < st[s].count; i++) {
            uint8_t out[3];

            for (c = 0; c < 3; c++) {
                /* Round down: never above the limit */
                int n = (int)(v[s][i][c] * scale);

                out[c] = n < 0 ? 0 : n > 255 ? 255 : n;
            }

            /* The library puts the colours in each strip's own order */
            leds->channel[s].leds[i] = (ws2811_led_t)out[0] << 16 |
                                       (ws2811_led_t)out[1] << 8 | out[2];
        }
    }

    return ws2811_render(leds) == WS2811_SUCCESS ? 0 : -1;
}

static void describe(const struct strip *st, const char *order)
{
    if (!st->count)
        fprintf(stderr, "%s: none", st->name);
    else if (st->mode == OFF)
        fprintf(stderr, "%s: %d LEDs%s%s%s, off", st->name, st->count,
                order ? " (" : "", order ? order : "", order ? ")" : "");
    else
        fprintf(stderr, "%s: %d LEDs%s%s%s, %s, %d%%", st->name, st->count,
                order ? " (" : "", order ? order : "", order ? ")" : "",
                st->colour, st->brightness);

    if (st->count && st->mode == VIDEO)
        fprintf(stderr, ", screen %d-%d%%", st->area[0], st->area[1]);

    if (st->count && st->mode != OFF &&
        (st->balance[0] != 100 || st->balance[1] != 100 ||
         st->balance[2] != 100))
        fprintf(stderr, ", balance %d,%d,%d", st->balance[0],
                st->balance[1], st->balance[2]);
}

/* Sets up the LEDs for the strips of cfg. *up: 1 if there are any. */
static int leds_start(ws2811_t *leds, const struct settings *cfg, int *up)
{
    const struct strip *st = cfg->st;
    ws2811_return_t ret;

    *up = 0;

    memset(leds, 0, sizeof(*leds));
    leds->freq = WS2811_TARGET_FREQ;
    leds->dmanum = DMA_CHANNEL;

    if (!st[RING].count && !st[TAPE].count)
        return 0;

    /* A pin with no LEDs is left alone. The library takes a tape on
     * channel 1 with nothing on channel 0. */
    if (st[RING].count) {
        leds->channel[RING].gpionum = RING_GPIO;
        leds->channel[RING].count = st[RING].count;
        leds->channel[RING].strip_type = WS2812_STRIP;
        leds->channel[RING].brightness = 255;
    }

    if (st[TAPE].count) {
        leds->channel[TAPE].gpionum = TAPE_GPIO;
        leds->channel[TAPE].count = st[TAPE].count;
        leds->channel[TAPE].strip_type = cfg->tape_type;
        leds->channel[TAPE].brightness = 255;
    }

    ret = ws2811_init(leds);
    if (ret != WS2811_SUCCESS) {
        fprintf(stderr, "lss-light: LEDs: %s\n",
                ws2811_get_return_t_str(ret));
        return -1;
    }

    *up = 1;
    return 0;
}

/* Turns the LEDs off, and lets them go */
static void leds_stop(ws2811_t *leds, int *up)
{
    int s;

    if (!*up)
        return;

    for (s = 0; s < STRIPS; s++)
        memset(leds->channel[s].leds, 0,
               sizeof(ws2811_led_t) * leds->channel[s].count);
    ws2811_render(leds);
    ws2811_wait(leds);
    ws2811_fini(leds);
    *up = 0;
}

static void describe_all(const struct settings *cfg)
{
    fprintf(stderr, "lss-light: ");
    describe(&cfg->st[RING], NULL);
    fprintf(stderr, "; ");
    describe(&cfg->st[TAPE], cfg->tape_order);
    fprintf(stderr, "; limit %d mA\n", cfg->limit_ma);
}

/* New settings, from the fifo of -u */
struct live {
    int fd;
    char buf[LINE_MAX_LSS];
    size_t len;
    int skip;                   /* in a line too long: dropped */
};

/* Reads what came on the fifo. Puts the last whole line that came in
 * line, and returns 1; 0 if no whole line came. */
static int live_read(struct live *lv, char line[LINE_MAX_LSS])
{
    int got = 0;

    for (;;) {
        ssize_t n = read(lv->fd, lv->buf + lv->len,
                         sizeof(lv->buf) - lv->len);
        char *nl;

        if (n <= 0)
            break;              /* nothing more for now */

        lv->len += n;

        while ((nl = memchr(lv->buf, '\n', lv->len)) != NULL) {
            size_t l = nl - lv->buf;

            if (!lv->skip) {
                memcpy(line, lv->buf, l);
                line[l] = '\0';
                got = 1;
            }

            lv->skip = 0;
            lv->len -= l + 1;
            memmove(lv->buf, nl + 1, lv->len);
        }

        if (lv->len == sizeof(lv->buf)) {
            fprintf(stderr, "lss-light: line too long, left out\n");
            lv->skip = 1;
            lv->len = 0;
        }
    }

    return got;
}

/* Reads a line of options into cfg. Fails if it cannot. */
static int live_settings(char *line, struct settings *cfg)
{
    char *argv[WORDS_MAX + 1], *word, *save;
    int argc = 0;

    argv[argc++] = "lss-light";

    for (word = strtok_r(line, " \t\r", &save); word;
         word = strtok_r(NULL, " \t\r", &save)) {
        if (argc == WORDS_MAX) {
            fprintf(stderr, "lss-light: too many words, left out\n");
            return -1;
        }
        argv[argc++] = word;
    }
    argv[argc] = NULL;

    /* An empty line says nothing */
    if (argc == 1)
        return -1;

    return options(argc, argv, cfg, NULL);
}

/* Waits until next, or until a line comes on the fifo of lv (NULL:
 * none). Returns 1 if one came. */
static int wait_until(const struct timespec *next, struct live *lv,
                      char line[LINE_MAX_LSS])
{
    struct pollfd pfd;
    struct timespec now, left;

    if (!lv) {
        while (!stopping &&
               clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                               next, NULL) == EINTR)
            ;
        return 0;
    }

    pfd.fd = lv->fd;
    pfd.events = POLLIN;

    while (!stopping) {
        if (live_read(lv, line))
            return 1;

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (!before(&now, next))
            return 0;

        left.tv_sec = next->tv_sec - now.tv_sec;
        left.tv_nsec = next->tv_nsec - now.tv_nsec;
        if (left.tv_nsec < 0) {
            left.tv_nsec += 1000000000L;
            left.tv_sec--;
        }

        if (ppoll(&pfd, 1, &left, NULL) == 0)
            return 0;
    }

    return 0;
}

/* Takes the settings of cfg into run, keeping the colours of the video
 * and those shown: the LEDs fade from them to the new ones. Returns 1
 * if the LEDs must be set up again. */
static int take(struct settings *run, const struct settings *cfg)
{
    int again = run->st[RING].count != cfg->st[RING].count ||
                run->st[TAPE].count != cfg->st[TAPE].count ||
                (cfg->st[TAPE].count && run->tape_type != cfg->tape_type);
    int s;

    for (s = 0; s < STRIPS; s++) {
        struct strip keep = run->st[s];

        run->st[s] = cfg->st[s];
        memcpy(run->st[s].video, keep.video, sizeof(keep.video));
        memcpy(run->st[s].shown, keep.shown, sizeof(keep.shown));
    }

    run->tape_type = cfg->tape_type;
    run->tape_order = cfg->tape_order;
    run->limit_ma = cfg->limit_ma;

    return again;
}

int main(int argc, char **argv)
{
    static struct snapshot snap;
    static struct live lv;
    static char line[LINE_MAX_LSS];
    static const float black[3] = { 0, 0, 0 };
    static const float one[3] = { 1, 1, 1 };
    struct settings run, cfg;
    struct strip *st = run.st;
    ws2811_t leds;
    struct sigaction sa;
    struct timespec next, now;
    const char *fifo = NULL;
    int up = 0, lit = 0, video_on = 0, wheel_made = 0, frame = 0, s, c, i;

    if (options(argc, argv, &run, &fifo) < 0)
        usage();

    if (fifo) {
        /* Read and write: with no one writing, no end of file */
        lv.fd = open(fifo, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (lv.fd < 0) {
            fprintf(stderr, "lss-light: %s: %s\n", fifo, strerror(errno));
            return 1;
        }
    }

    if (!fifo && !st[RING].count && !st[TAPE].count) {
        fprintf(stderr, "lss-light: no LEDs\n");
        return 0;
    }

    if (leds_start(&leds, &run, &up) < 0)
        return 1;

    describe_all(&run);

    for (s = 0; s < STRIPS; s++)
        if (st[s].count && st[s].mode != OFF)
            lit = 1;

    if (!fifo && !lit) {
        /* The buffers start black: make sure the LEDs are off */
        leds_stop(&leds, &up);
        fprintf(stderr, "lss-light: all off\n");
        return 0;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    /* The video comes first */
    setpriority(PRIO_PROCESS, 0, 10);

    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!stopping) {
        int need_video = 0, turning = 0, moving = 0;

        for (s = 0; s < STRIPS; s++) {
            if (!st[s].count)
                continue;
            if (st[s].mode == VIDEO)
                need_video = 1;
            if (st[s].mode == RAINBOW)
                turning = 1;
        }

        /* Set up on first use: the settings may change */
        if (need_video && !video_on) {
            for (i = 0; i < 256; i++)
                snap.linear[i] = powf(i / 255.0f, GAMMA);

            bcm_host_init();
            video_on = 1;
        }

        if (turning && !wheel_made) {
            make_wheel();
            wheel_made = 1;
        }

        /* Without a snapshot, the colours stay as they were */
        if (need_video && frame++ % SNAP_EVERY == 0 &&
            snapshot_take(&snap) == 0)
            for (s = 0; s < STRIPS; s++)
                if (st[s].count && st[s].mode == VIDEO)
                    snapshot_area(&snap, st[s].area, st[s].video);

        /* For the rainbow, shown fades from black to full, as the
         * other colours do */
        for (s = 0; s < STRIPS; s++) {
            const float *target = st[s].mode == VIDEO ? st[s].video :
                                  st[s].mode == FIXED ? st[s].fixed :
                                  st[s].mode == RAINBOW ? one : black;

            for (c = 0; c < 3; c++) {
                float d = target[c] - st[s].shown[c];

                st[s].shown[c] += d * FADE;
                if (fabsf(d) > SETTLED)
                    moving = 1;
            }
        }

        if (up && show(&leds, st, run.limit_ma,
                       fmod((next.tv_sec % 100000 + next.tv_nsec / 1e9) /
                            RAINBOW_S, 1.0)) < 0) {
            fprintf(stderr, "lss-light: could not update the LEDs\n");
            break;
        }

        add_ns(&next, need_video || turning || moving ? FRAME_NS : IDLE_NS);

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (before(&next, &now)) {
            /* Fell behind (the video comes first): do not catch up */
            next = now;
            if (!fifo || !live_read(&lv, line))
                continue;
        } else if (!wait_until(&next, fifo ? &lv : NULL, line)) {
            continue;
        }

        /* New settings: take them, and show them straight away */
        if (live_settings(line, &cfg) < 0) {
            fprintf(stderr, "lss-light: settings left out\n");
            continue;
        }

        if (take(&run, &cfg)) {
            leds_stop(&leds, &up);
            if (leds_start(&leds, &run, &up) < 0)
                fprintf(stderr, "lss-light: the LEDs stay off\n");
        }

        describe_all(&run);
        clock_gettime(CLOCK_MONOTONIC, &next);
    }

    /* Turn the LEDs off */
    leds_stop(&leds, &up);

    if (video_on) {
        snapshot_close(&snap);
        bcm_host_deinit();
    }

    return 0;
}
