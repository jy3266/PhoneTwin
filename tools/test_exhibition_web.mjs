// 몰입 보기 "전시" in a real browser with a local relay (never the live one): node tools/test_exhibition_web.mjs <screenshot folder>
// needs puppeteer-core next to it (npm i puppeteer-core@23.11.1; copy this file there and set PT_ROOT to PhoneTwin_v4)
import puppeteer from 'puppeteer-core'; import { spawn } from 'child_process'; import http from 'http'; import fs from 'fs'; import path from 'path'; import os from 'os'; import { createRequire } from 'module';
const ROOT = path.resolve(process.env.PT_ROOT || '.'), OUT = process.argv[2] || '.', RELAY = 18381, KEY = 'k', SCAN = 'sample_test_room', WebSocket = createRequire(path.join(ROOT, 'relay', 'x.js'))('ws');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms)); let failed = 0; const check = (n, ok, x) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${n}${!ok && x !== undefined ? ' · ' + JSON.stringify(x) : ''}`); if (!ok) failed++; };
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pt-exh-')), relay = spawn(process.execPath, [path.join(ROOT, 'relay', 'server.js')], { env: { ...process.env, PORT: String(RELAY), RELAY_KEY: KEY, TRAILS_FILE: path.join(tmp, 't.json') }, stdio: 'ignore' });
const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json' }; 
const web = http.createServer((q, r) => { const p = path.resolve(path.join(ROOT, decodeURIComponent(new URL(q.url, 'http://x').pathname))); if (!p.startsWith(ROOT) || (p.endsWith('.exh') && /nobake/.test(q.headers.referer || '')) || !fs.existsSync(p) || fs.statSync(p).isDirectory()) { r.writeHead(404); return r.end(); } r.writeHead(200, { 'Content-Type': types[path.extname(p)] || 'application/octet-stream' }); fs.createReadStream(p).pipe(r); }).listen(0);
await sleep(700); const errors = [], URLOF = (q, scan) => `http://127.0.0.1:${web.address().port}/immersive.html?relay=ws://127.0.0.1:${RELAY}${/room=/.test(q) ? '' : '&room=extest'}${q}#${scan}`;
const browser = await puppeteer.launch({ executablePath: 'C:/Program Files/Google/Chrome/Application/chrome.exe', headless: 'new', args: ['--use-angle=d3d11', '--ignore-gpu-blocklist', '--force_high_performance_gpu', '--window-size=1280,800'] });
async function open(q = '', scan = SCAN, mobile) {
  const p = await (await browser.createBrowserContext()).newPage(); p.on('pageerror', (e) => errors.push(String(e))); p.on('console', (m) => { if (m.type() === 'error' && !/favicon|404|401|409|REFUSED/.test(m.text())) errors.push(m.text()); });
  await p.setViewport(mobile ? { width: 390, height: 844, isMobile: true, hasTouch: true, deviceScaleFactor: 2 } : { width: 1280, height: 800 }); await p.goto(URLOF(q, scan), { waitUntil: 'domcontentloaded' }); await p.waitForFunction(() => window.__immersive && window.__immersive.ex.st.ready, { timeout: 30000 }); return p;
}
const st = (p) => p.evaluate(() => { const e = window.__immersive.ex, s = e.st; return { phase: s.phase, tracking: s.tracking, full: s.full, sec: e.seconds(), focus: s.focus >= 0 ? e.objs[s.focus].name : '', bare: e.vol.active.length, front: e.front(), waves: s.waves.filter((w) => w.amp > 0).length, touched: e.objs.filter((x) => !x.shell && e.touched(x)).length, path: s.path.length, chip: document.getElementById('chipText').textContent, gate: !document.getElementById('gate').classList.contains('hidden'), audio: e.audio && e.audio.state, loops: e.objs.filter((x) => x.loop && x.loop.g).length, from: window.__immersive.info.from }; });
// where an object (its middle) is on the screen now
const spot = (p, i) => p.evaluate((k) => { const I = window.__immersive, e = I.ex, at = (o) => I.camera.position.clone().set(...e.toS(o.centre)).project(I.camera), x = e.objs.filter((o) => !o.shell && Math.abs(at(o).x) < 0.8 && Math.abs(at(o).y) < 0.7)[k], v = at(x); return { x: (v.x + 1) / 2 * innerWidth, y: (1 - v.y) / 2 * innerHeight, name: x.name }; }, i);
async function signedIn() {
  const p = await open(); let s = await st(p); check('opens as 전시, behind the sign-in the demo visitor walks', s.gate && await p.evaluate(() => document.body.classList.contains('exh') && document.querySelector('#look .on').dataset.v === '3'), s);
  await p.waitForFunction(() => window.__immersive.trails.state.ready); await p.type('#gateId', '전시시험'); await p.type('#gatePin', '4821'); await p.click('#gateForm button[type=submit]'); await p.waitForFunction(() => window.__immersive.trails.state.sid, { timeout: 8000 }); await sleep(700);
  s = await st(p); check('체험 시작 = a new visit, clean dust, standing still', s.phase === 'visiting' && s.sec < 3 && s.touched === 0, s);
  const at = await spot(p, 0); await p.mouse.click(at.x, at.y); await sleep(3800); s = await st(p);
  check('click on an object: the hand goes there, the camera moves in, the light starts', s.focus === at.name && s.waves > 0 && s.front > 5 && s.bare > 0, { at, s }); const f1 = s.front; await p.screenshot({ path: path.join(OUT, 'exh_touch.png') });
  check('sound: running after the click, the object\'s sound on', s.audio === 'running' && (s.loops > 0 || await p.evaluate(() => window.__immersive.ex.objs.some((x) => x.calm))), s);
  await sleep(1500); s = await st(p); check('the light spreads slowly (15-60 cm in 1.5 s)', s.front - f1 > 15 && s.front - f1 < 60, [f1, s.front]); await sleep(3000); s = await st(p); check('staying fills the picture', s.full > 0.9, s.full); await p.screenshot({ path: path.join(OUT, 'exh_full.png') });
  await p.keyboard.down('s'); await sleep(2500); await p.keyboard.up('s'); await sleep(1500); s = await st(p); check('walking away with the keyboard: the picture calms down', s.full < 0.5 && /키보드/.test(s.from), s);
  await p.click('#endBtn'); await sleep(2500); s = await st(p); check('체험 끝내기 = after the visit: what was touched, the walk', s.phase === 'review' && s.touched > 0 && s.path > 10, s);
  await p.evaluate(() => { document.getElementById('gate').classList.add('hidden'); document.body.classList.remove('gated'); }); await sleep(300); await p.screenshot({ path: path.join(OUT, 'exh_review.png') });
  await p.keyboard.press('p'); await sleep(600); check('P: the earlier look and back', await p.evaluate(() => !document.body.classList.contains('exh') && window.__immersive.uniforms.uMode.value === 1 && document.querySelector('#cam .on').dataset.v !== 'auto')); await p.keyboard.press('p'); await sleep(300); check('P again: 전시', await p.evaluate(() => document.body.classList.contains('exh')));
}
async function realPerson() {
  const p = await open('&room=exreal'), ws = new WebSocket(`ws://127.0.0.1:${RELAY}/ws?room=exreal&role=unreal&key=${KEY}`); await new Promise((r) => ws.once('open', r)); let q = null, valid = 1, seq = 0;
  await p.evaluate(() => { document.getElementById('gate').classList.add('hidden'); document.body.classList.remove('gated'); });
  const spotR = await p.evaluate(() => { const e = window.__immersive.ex, x = e.objs.filter((o) => !o.shell)[0]; const c = x.cells, k = 0; let b = -1, bd = -1e9; for (let i = 0; i < c.length; i += 3) if (c[i + 2] > bd) { bd = c[i + 2]; b = i; } return [c[b] / 100, -c[b + 1] / 100, (c[b + 2] + x.r + 5) / 100]; });
  q = [spotR[0], spotR[1], spotR[2] + 1]; const t = setInterval(() => { q[2] += (spotR[2] - q[2]) * 0.08; ws.send(`PTU1,${++seq},${valid},phone,${q.map((v) => v.toFixed(4)).join(',')},0,0,0,-1,${SCAN}\n`); }, 50);
  await sleep(5000); let s = await st(p); check('a real person (relay) moves the light and touches', s.tracking && /실제 관객/.test(s.from) && s.waves > 0 && s.phase === 'visiting', s); await p.mouse.click(300, 400); await sleep(400); check('while the system is on a click does not move the hand', /실제 관객/.test((await st(p)).from));
  valid = 0; await sleep(1500); s = await st(p); check('the phone stops its walking test: after the visit', s.phase === 'review', s); clearInterval(t); ws.close();
}
async function others() {
  const p = await open('&nobake=1'); let s = await st(p); check('no baked file: the plain scan instead', await p.evaluate(() => window.__immersive.ex.st.plain && window.__immersive.ex.st.count > 1000), s);
  const m = await open('', 'phone_scan_20261030_1311', true); await m.evaluate(() => { document.getElementById('gate').classList.add('hidden'); document.body.classList.remove('gated'); }); await sleep(1500); const at = await spot(m, 0); await m.touchscreen.tap(at.x, at.y); await sleep(3500); s = await st(m);
  check('phone: a tap sends the hand, fewer points', s.focus && s.waves > 0 && await m.evaluate(() => window.__immersive.ex.st.budget <= 260000), { at, s }); await m.screenshot({ path: path.join(OUT, 'exh_phone.png') });
}
try { const r = await Promise.allSettled([signedIn(), realPerson(), others()]); r.forEach((x) => { if (x.status === 'rejected') check('ran to the end', false, String(x.reason).slice(0, 400)); }); check('no script errors', !errors.length, errors); }
finally { await browser.close(); web.close(); relay.kill(); }
console.log(failed ? `${failed} FAILED` : 'all passed'); process.exit(failed ? 1 : 0);
