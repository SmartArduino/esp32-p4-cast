// Drives web/index.html in headless Chrome. This file plays the board.
// Usage: CHROME=/path/to/chrome node test/test_page.mjs [--shots]      (Node 22 or newer)
// With a certificate from "test/run.sh certificate" it also goes through the
// browser's warning, as people have to.
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { createServer as createSecureServer } from 'node:https';
import { networkInterfaces, tmpdir } from 'node:os';
import { join } from 'node:path';

const root = new URL('..', import.meta.url);
const shots = process.argv.includes('--shots');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let checks = 0;
function check(ok, what) {
  if (!ok) throw new Error(`failed: ${what}`);
  checks++;
}

// ---- the board
const board = { owner: 0, pictures: [], alive: 0, stops: 0, strangers: 0, atOnce: 0, most: 0 };
function jpegSize(b) {
  for (let at = 2; at + 9 < b.length;) {
    const marker = b[at + 1];
    if (marker >= 0xC0 && marker <= 0xC2) return { width: b.readUInt16BE(at + 7), height: b.readUInt16BE(at + 5), baseline: marker === 0xC0 };
    at += 2 + b.readUInt16BE(at + 2);
  }
  return null;
}
async function serve(req, res) {
  const url = new URL(req.url, 'http://board'), id = Number(url.searchParams.get('id'));
  const body = [];
  for await (const part of req) body.push(part);
  const end = (status, text, type = 'text/plain') => { res.writeHead(status, { 'Content-Type': type }); res.end(text); };
  if (req.method === 'GET' && url.pathname === '/') return end(200, readFileSync(new URL('web/index.html', root)), 'text/html; charset=utf-8');
  if (url.pathname === '/info') return end(200, '{"name":"P4 Cast 3A7C","width":480,"height":854,"screen":true}', 'application/json');
  if (req.method !== 'POST') return end(404, '');
  if (!req.headers['x-p4-cast']) { board.strangers++; return end(403, 'not from the page'); }
  if (url.pathname === '/picture') {
    board.most = Math.max(board.most, ++board.atOnce);
    await sleep(25);                    // the time a picture needs
    board.atOnce--;
    if (url.searchParams.get('start')) board.owner = id;
    if (!id || id !== board.owner) return end(409, 'ended');
    const data = Buffer.concat(body);
    board.pictures.push({ ...jpegSize(data), data, photo: url.searchParams.has('photo'), turn: url.searchParams.has('turn'), start: url.searchParams.has('start') });
    return end(200, 'ok');
  }
  if (url.pathname === '/alive') { board.alive++; return id === board.owner ? end(200, 'ok') : end(409, 'ended'); }
  if (url.pathname === '/stop') { board.stops++; if (id === board.owner) board.owner = 0; return end(200, 'ok'); }
  end(404, '');
}
const server = createServer(serve);
await new Promise((r) => server.listen(0, r));
const port = server.address().port;
const elsewhere = createServer((req, res) => { res.writeHead(200, { 'Content-Type': 'text/html' }); res.end('<p id=state>'); });
await new Promise((r) => elsewhere.listen(0, '127.0.0.1', r));

// ---- the browser
const profile = mkdtempSync(join(tmpdir(), 'p4-cast-'));
const chrome = spawn(process.env.CHROME, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run',
  '--auto-accept-this-tab-capture', '--auto-select-tab-capture-source-by-title=Moving', '--lang=zh-CN', '--window-size=1280,800', 'about:blank']);
const address = await new Promise((resolve, reject) => {
  let log = '';
  chrome.stderr.on('data', (d) => { log += d; const m = log.match(/ws:\/\/\S+/); if (m) resolve(m[0]); });
  chrome.on('exit', () => reject(new Error(`Chrome did not start: ${log}`)));
});
const socket = new WebSocket(address);
await new Promise((r) => { socket.onopen = r; });
let serial = 0;
const waiting = new Map(), problems = [];
socket.onmessage = ({ data }) => {
  const m = JSON.parse(data);
  if (m.id) { const w = waiting.get(m.id); waiting.delete(m.id); m.error ? w.reject(new Error(m.error.message)) : w.resolve(m.result); }
  if (m.method === 'Runtime.exceptionThrown') problems.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
};
const call = (method, params = {}, sessionId) => new Promise((resolve, reject) => {
  waiting.set(++serial, { resolve, reject });
  socket.send(JSON.stringify({ id: serial, method, params, sessionId }));
});
async function open(url) {
  const { targetId } = await call('Target.createTarget', { url });
  const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
  await call('Runtime.enable', {}, sessionId);
  await call('Page.enable', {}, sessionId);
  const tab = {
    targetId, sessionId,
    call: (method, params) => call(method, params, sessionId),
    async run(expression) {
      const r = await call('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true }, sessionId);
      if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
      return r.result.value;
    },
    async until(expression, what, ms = 10000) {
      for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (await tab.run(expression)) return check(true, what);
      throw new Error(`failed: ${what}; the page says: ${await tab.run("document.getElementById('state').textContent")}`);
    },
  };
  await sleep(500);
  return tab;
}

try {
  const moving = 'data:text/html,' + encodeURIComponent(`<title>Moving</title><body style="margin:0;background:#138"><div id=a style="position:absolute;width:200px;height:200px;background:#fc3"></div>
    <script>let n=0;window.go=true;setInterval(()=>{if(go)a.style.left=(n=(n+7)%900)+'px'},16)</script>`);
  const other = await open(moving);
  const page = await open(`http://127.0.0.1:${port}/`);
  await page.until("document.getElementById('name').textContent === 'P4 Cast 3A7C'", 'name of the board');
  check(await page.run("!document.getElementById('can').hidden && document.getElementById('secure').hidden && document.getElementById('cannot').hidden"), 'a secure page can share');
  if (shots) {
    const shot = async (file, width, height) => {
      await page.call('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 2, mobile: width < 500 });
      await sleep(200);
      writeFileSync(new URL(file, root), Buffer.from((await page.call('Page.captureScreenshot', { format: 'png' })).data, 'base64'));
      check(await page.run('document.documentElement.scrollWidth <= innerWidth'), 'no sideways scrolling');
    };
    await shot('docs/page.png', 600, 550);
    await shot('build/page-phone.png', 375, 760);
    await page.call('Emulation.clearDeviceMetricsOverride');
  }

  // Sizes
  const sizes = await page.run(`[[1920,1080,true],[1280,800,true],[2560,1440,false],[1080,2400,true],[300,200,true],[3000,10,true]]
    .map(([w,h,t]) => sized(w,h,t,{width:480,height:854}))`);
  check(JSON.stringify(sizes) === JSON.stringify([[848, 480], [768, 480], [480, 272], [384, 848], [304, 208], [848, 16]]), `sizes ${JSON.stringify(sizes)}`);

  // A screen
  await page.run("document.getElementById('share').click()");
  await page.until("/每秒 \\d+ 张/.test(document.getElementById('state').textContent)", 'sharing');
  const some = board.pictures.length;
  check(some > 20 && board.pictures[0].start && board.pictures.slice(1).every((p) => !p.start), `${some} pictures, one start`);
  check(board.pictures.every((p) => p.baseline && p.width % 16 === 0 && p.height % 16 === 0 && p.width <= 864 && p.height <= 480 && p.turn && !p.photo), 'pictures the decoder takes');
  check(board.most === 1, 'one picture at a time');
  check(!board.pictures[some - 1].data.equals(board.pictures[some - 2].data), 'it moves');
  // Nothing changes: the page only says that it is there.
  await other.run('go = false');
  await sleep(1000);
  const still = board.pictures.length, alive = board.alive;
  await sleep(4000);
  check(board.pictures.length - still <= 3 && board.alive > alive, `a still screen sends ${board.pictures.length - still} pictures and ${board.alive - alive} signs of life`);
  await other.run('go = true');
  await sleep(1000);
  check(board.pictures.length > still + 5, 'and goes on');
  await page.run("document.getElementById('stop').click()");
  await sleep(300);
  const stopped = board.pictures.length;
  await sleep(700);
  check(board.stops === 1 && board.owner === 0 && board.pictures.length === stopped, 'stopped');
  check(await page.run("document.getElementById('stop').hidden"), 'no stop button');

  // Someone else takes over
  await page.run("document.getElementById('share').click()");
  await page.until("/每秒/.test(document.getElementById('state').textContent)", 'sharing again');
  board.owner = 7;
  await page.until("/换成别的设备/.test(document.getElementById('state').textContent)", 'told about it');
  check(await page.run('current === null'), 'the capture has ended');

  // The way for browsers that cannot hand frames to a worker
  await page.run('window.MediaStreamTrackProcessor = undefined');
  let before = board.pictures.length;
  await page.run("document.getElementById('share').click()");
  await page.until("/每秒 \\d+ 张/.test(document.getElementById('state').textContent)", 'sharing without frames');
  check(board.pictures.length - before > 20 && board.pictures.at(-1).width >= 480, `${board.pictures.length - before} pictures`);

  // A photo replaces it
  await page.run(`(async () => {
    const c = new OffscreenCanvas(3000, 2000), p = c.getContext('2d');
    p.fillStyle = '#c40'; p.fillRect(0, 0, 3000, 2000);
    await photo(new File([await c.convertToBlob({ type: 'image/png' })], 'a.png', { type: 'image/png' }));
  })()`);
  const photo = board.pictures.at(-1);
  check(photo.photo && photo.start && photo.width === 720 && photo.height === 480, `photo ${photo.width}x${photo.height}`);
  check(await page.run("/已经显示/.test(document.getElementById('state').textContent)"), 'photo shown');
  before = board.pictures.length;
  await sleep(600);
  check(board.pictures.length === before, 'the screen no longer interferes');
  await page.run("photo(new File(['no picture'], 'a.jpg', { type: 'image/jpeg' }))");
  check(await page.run("/打不开/.test(document.getElementById('state').textContent)"), 'not a photo');

  // Another web site
  const evil = await open(`http://127.0.0.1:${elsewhere.address().port}/`);
  await evil.run(`fetch('http://127.0.0.1:${port}/picture?id=5&start=1', { method: 'POST', body: 'x', mode: 'no-cors' }).catch(() => {})`);
  await evil.run(`fetch('http://127.0.0.1:${port}/picture?id=5&start=1', { method: 'POST', body: 'x', headers: { 'X-P4-Cast': '1' } }).catch(() => {})`);
  check(board.strangers === 1 && board.pictures.length === before, `other sites are kept out (${board.strangers})`);

  // The same page from another machine's point of view
  const host = Object.values(networkInterfaces()).flat().find((a) => a.family === 'IPv4' && !a.internal)?.address;
  const files = ['test-key.pem', 'test-cert.pem'].map((name) => new URL(`build/${name}`, root));
  if (!host || !files.every((f) => existsSync(f))) {
    console.log('page: no certificate in build/, HTTPS skipped');
  } else {
    const plain = await open(`http://${host}:${port}/`);
    await plain.until("document.getElementById('name').textContent === 'P4 Cast 3A7C'", 'over HTTP');
    check(await plain.run("document.getElementById('can').hidden && !document.getElementById('secure').hidden && document.getElementById('cannot').hidden"), 'HTTP page sends to HTTPS');
    await plain.run(`(async () => { const c = new OffscreenCanvas(1200, 1600); c.getContext('2d').fillRect(0, 0, 1200, 1600);
      await photo(new File([await c.convertToBlob({ type: 'image/jpeg' })], 'a.jpg', { type: 'image/jpeg' })); })()`);
    check(board.pictures.at(-1).photo && board.pictures.at(-1).width === 480 && board.pictures.at(-1).height === 640, 'photos work without HTTPS');

    const secure = createSecureServer({ key: readFileSync(files[0]), cert: readFileSync(files[1]) }, serve);
    await new Promise((r) => secure.listen(0, r));
    const warned = await open(`https://${host}:${secure.address().port}/`);
    check(await warned.run("!!document.getElementById('proceed-link') && !document.getElementById('share')"), 'the browser warns');
    await warned.run("document.getElementById('details-button').click(); document.getElementById('proceed-link').click()");
    await sleep(1000);
    await warned.until("window.isSecureContext && document.getElementById('name')?.textContent === 'P4 Cast 3A7C'", 'and goes on');
    check(await warned.run("!document.getElementById('can').hidden"), 'it can share now');
    before = board.pictures.length;
    await warned.run("document.getElementById('share').click()");
    await warned.until("/每秒 \\d+ 张/.test(document.getElementById('state').textContent)", 'sharing over HTTPS');
    check(board.pictures.length - before > 20, `${board.pictures.length - before} pictures over HTTPS`);
    await warned.run("document.getElementById('stop').click()");
    await sleep(300);
    secure.close();
    secure.closeAllConnections();
    console.log('page: HTTPS with the certificate of a board works');
  }
  check(!problems.length, problems.join('\n'));
  console.log(`page: ${checks} checks passed`);
} catch (e) {
  console.error(e.message, problems.join('\n'));
  process.exitCode = 1;
} finally {
  socket.close();
  chrome.kill();
  server.close();
  elsewhere.close();
  elsewhere.closeAllConnections();
  server.closeAllConnections();
  await sleep(500);
  try { rmSync(profile, { recursive: true, force: true }); } catch { /* Chrome is still closing its files */ }
}
