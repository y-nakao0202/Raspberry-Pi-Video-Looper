// demo.mp4: the demo of the settings screen (board/tt_rpi/settings.html),
// as a video for LSS. lss-player --live plays it, over and over, while
// LSS-Settings.exe shows the demo: LSS shows what the screen shows.
//
// The demo is the same every DEMO_S (70) seconds: the video is one turn of
// it, and loops without a jump.
//
//   node make-demo.js [out.mp4]
//
// Needs Playwright (Chromium) and ffmpeg with libx264. Writes
// board/tt_rpi/rootfs-overlay/usr/share/lss/demo.mp4 by default.
const { chromium } = require('playwright');
const { spawn } = require('child_process');
const path = require('path');

const W = 440, H = 1920, FPS = 30;
const root = path.resolve(__dirname, '../..');
const page = 'file://' + path.join(root, 'board/tt_rpi/settings.html');
const out = process.argv[2] || path.join(root, 'board/tt_rpi/rootfs-overlay/usr/share/lss/demo.mp4');

(async () => {
  const browser = await chromium.launch();
  const p = await browser.newPage({ viewport: { width: 800, height: 600 } });
  await p.goto(page);
  const seconds = await p.evaluate(() => LSS.DEMO_S);
  const frames = seconds * FPS;

  // H.264 High profile, level 4.0, yuv420p, BT.709: as the Pi's GPU
  // decodes it. A full frame every 5 s: small, with smooth gradients.
  const ff = spawn('ffmpeg', [
    '-y', '-loglevel', 'error',
    '-f', 'image2pipe', '-framerate', String(FPS), '-c:v', 'png', '-i', '-',
    '-c:v', 'libx264', '-profile:v', 'high', '-level', '4.0',
    '-preset', 'slow', '-crf', '20', '-maxrate', '3M', '-bufsize', '6M',
    '-pix_fmt', 'yuv420p', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709',
    '-g', String(FPS * 5), '-movflags', '+faststart', '-an',
    out,
  ], { stdio: ['pipe', 'inherit', 'inherit'] });
  const done = new Promise((resolve, reject) => ff.on('close', c => (c ? reject(new Error('ffmpeg ' + c)) : resolve())));

  await p.evaluate(([w, h]) => {
    window.__c = document.createElement('canvas');
    window.__c.width = w;
    window.__c.height = h;
    window.__x = window.__c.getContext('2d');
  }, [W, H]);

  for (let f = 0; f < frames; f++) {
    const png = await p.evaluate(t => {
      LSS.drawDemo(window.__x, window.__c.width, window.__c.height, t);
      return window.__c.toDataURL('image/png').split(',')[1];
    }, f / FPS);
    if (!ff.stdin.write(Buffer.from(png, 'base64')))
      await new Promise(r => ff.stdin.once('drain', r));
    if (f % (FPS * 10) === 0) process.stderr.write(`${f / FPS} s\n`);
  }

  ff.stdin.end();
  await done;
  await browser.close();
  console.log(out);
})().catch(e => { console.error(e); process.exit(1); });
