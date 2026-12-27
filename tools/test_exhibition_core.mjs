// The exhibition's parts without a screen: node tools/test_exhibition_core.mjs
import fs from 'fs'; import path from 'path'; import zlib from 'zlib'; import { fileURLToPath } from 'url';
import { parseBake, fromScan, frameOf, shuffle, RevealVolume, makeObjects, measure, handSpot, dist } from '../web/exhibition_core.js';
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..'); let failed = 0;
const check = (n, ok, x) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${n}${!ok && x !== undefined ? ' · ' + JSON.stringify(x) : ''}`); if (!ok) failed++; };
const json = (f) => JSON.parse(fs.readFileSync(path.join(ROOT, f), 'utf8'));
const f = frameOf({ a: [1, 0.2, 3], b: [1.6, 0.2, 3.8] }), p = f.toL(1.6, 0.2, 3.8), back = f.toS(f.toL(0.3, 1.1, -2));
check('frame: B lies 1 m along +X from A', dist(p, [100, 0, 0]) < 1e-6, p); check('frame: there and back', Math.hypot(back[0] - 0.3, back[1] - 1.1, back[2] + 2) < 1e-9, back);
const m = f.matrix, q = f.toS([12, -34, 56]), g = [0, 1, 2].map((r) => m[r] * 12 + m[4 + r] * -34 + m[8 + r] * 56 + m[12 + r]); check('frame: the matrix does the same', Math.hypot(...g.map((v, i) => v - q[i])) < 1e-9, [q, g]);
for (const s of json('web_scans/index.json').scans) {
  const file = path.join(ROOT, 'web_scans', `${s.id}.exh`); if (!fs.existsSync(file)) { check(`${s.id}: baked`, false); continue; }
  const d = parseBake(zlib.gunzipSync(fs.readFileSync(file))), col = json(`web_scans/${s.id}.collision.json`), meta = json(`web_scans/${s.id}.json`), a = frameOf(meta), objs = makeObjects(col, d);
  let far = 0, cls = 0; for (let i = 0; i < d.n; i++) { const grp = d.group[i]; if (d.pos[i * 4 + 3] > 31) cls++; if (!grp) continue; const o = d.head.objects[grp - 1]; for (let k = 0; k < 3; k++) { const v = d.min[k] + (d.pos[i * 4 + k] + 0.5) / 16384 * d.size[k]; if (v < o.min[k] - 12 || v > o.max[k] + 12) { far++; break; } } }
  const boxes = objs.filter((o) => !o.shell && (o.min.some((v, k) => v > o.hi[k] + 5) || o.max.some((v, k) => v < o.lo[k] - 5))).map((o) => o.name);
  check(`${s.id}: ${d.n} points, same frame, every object where its collision is`, d.n > s.points * 0.8 && dist(a.origin, d.frame.origin) < 0.1 && Math.abs(a.cos - d.frame.cos) < 1e-4 && !cls && far < d.n * 0.01 && objs.every((o) => o.group > 0) && !boxes.length, { far, cls, boxes, ids: objs.filter((o) => !o.group).map((o) => o.name) });
}
{ const d = parseBake(zlib.gunzipSync(fs.readFileSync(path.join(ROOT, 'web_scans/sample_test_room.exh')))), s = shuffle(d), k = Math.floor(d.n / 8); let a = 0, b = 0; for (let i = 0; i < d.n; i++) { a += s.pos[i * 4]; if (i < k) b += s.pos[i * 4]; }
  check('shuffle: nothing lost, the first part is the whole room', new Set(s.idx).size === d.n && Math.abs(a / d.n - b / k) < 200, [a / d.n, b / k]); }
{ const v = new RevealVolume([0, 0, 0], [200, 200, 200], 2e5), h = [100, 100, 100]; v.takeDirty(); for (let i = 0; i < 60; i++) v.sweep(h, 30, 1 / 30, 5, i / 30);
  check('dust: bare at the hand, still dusty 40 cm away', v.now[v.at(h)] > 0.9 && v.now[v.at([100, 140, 100])] === 0, [v.now[v.at(h)]]); const r = v.takeDirty(); check('dust: only the changed slices are sent', r && r[1] - r[0] < v.n[2] * 0.4, r);
  for (let i = 0; i < 30; i++) v.settle(1 / 30, 7, 1.2, 2 + i / 30); check('dust: waits before it settles', v.now[v.at(h)] > 0.9); for (let i = 0; i < 400; i++) v.settle(1 / 30, 7, 1.2, 4 + i / 30);
  check('dust: settles again, the record stays', v.now[v.at(h)] === 0 && v.active.length === 0 && v.share([v.at(h)]) === 1); v.clear(); check('dust: a new visit starts clean', v.share([v.at(h)]) === 0); }
{ const xyz = [], cells = []; for (let x = 0; x < 10; x++) for (let y = 0; y < 10; y++) for (let z = 0; z < 10; z++) { cells.push(x, y, z); xyz.push((x + 0.5) * 0.04, (y + 0.5) * 0.04, (z + 0.5) * 0.04); } xyz.push(2, 0, 2);
  const file = { voxel: 0.04, collisions: [{ id: 7, name: '상자', cells }] }, d = fromScan(new Float32Array(xyz), null, null, file, 0), [o] = makeObjects(file, d); check('without a bake: points belong to the object they lie in', d.group[0] === 1 && d.group[1000] === 0 && o.group === 1);
  measure(o, [50, 20, 20]); check('hand to surface: 10 cm', Math.abs(o.handD - 10) < 0.5, o.handD); const s = handSpot(o, [150, 20, 100], 0); check('hand spot faces the visitor', s.out[0] > 0.9 && s.cell[0] > 30, s); }
console.log(failed ? `${failed} FAILED` : 'all passed'); process.exit(failed ? 1 : 0);
