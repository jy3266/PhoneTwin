// The parts of the exhibition that need no screen (tools/test_exhibition_core.mjs runs them in node): the baked points,
// the dust grid (FRevealVolume in Unreal), the objects the hand can reach.
import { VOXEL, voxelOf } from './collision_core.js';

export const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
export const lerp = (a, b, t) => a + (b - a) * t;
export const smooth = (a, b, x) => { const t = clamp((x - a) / (b - a || 1e-9), 0, 1); return t * t * (3 - 2 * t); };
export const dist = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);

/** The frame Unreal shows a scan in (cm, Z up, A at the origin, A->B = +X) and back to the scan's own (m, Y up). */
export function frameOf(meta) {
  let o = [0, 0, 0], c = 1, s = 0;
  if (meta && Array.isArray(meta.a) && Array.isArray(meta.b)) {
    const dx = meta.b[0] - meta.a[0], dy = meta.b[2] - meta.a[2], l = Math.hypot(dx, dy);
    if (l > 1e-3) { o = [meta.a[0] * 100, meta.a[2] * 100, meta.a[1] * 100]; c = dx / l; s = dy / l; }
  }
  return makeFrame(o, c, s);
}
export function makeFrame(o, c, s) {
  return {
    origin: o, cos: c, sin: s,
    toL(x, y, z) { const dx = x * 100 - o[0], dy = z * 100 - o[1]; return [c * dx + s * dy, -s * dx + c * dy, y * 100 - o[2]]; },
    toS(p) { return [(c * p[0] - s * p[1] + o[0]) / 100, (p[2] + o[2]) / 100, (s * p[0] + c * p[1] + o[1]) / 100]; },
    dirL(x, y, z) { return [c * x + s * z, -s * x + c * z, y]; },
    // column-major L -> S, for the graphics card
    matrix: [c / 100, 0, s / 100, 0, -s / 100, 0, c / 100, 0, 0, 0.01, 0, 0, o[0] / 100, o[2] / 100, o[1] / 100, 1],
  };
}

/** web_scans/<id>.exh (tools/bake_exhibition.mjs, PROTOCOL.md §7), already unzipped. */
export function parseBake(buf) {
  const u8 = new Uint8Array(buf), dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
  if (String.fromCharCode(...u8.subarray(0, 4)) !== 'PTX2') throw new Error('not an exhibition file');
  const len = dv.getUint32(4, true), head = JSON.parse(new TextDecoder().decode(u8.subarray(8, 8 + len))), n = head.points, b = u8.subarray(8 + len);
  if (b.length !== n * 10) throw new Error('exhibition file cut short');
  const pos = new Uint16Array(n * 4), col = new Uint8Array(n * 4), at = [0, 0, 0], cc = [0, 0, 0];
  for (let i = 0; i < n; i++) {
    for (let a = 0; a < 3; a++) {
      const z = b[a * 2 * n + i] | (b[(a * 2 + 1) * n + i] << 8);
      at[a] += (z >>> 1) ^ -(z & 1); pos[i * 4 + a] = at[a];
      cc[a] = (cc[a] + b[(6 + a) * n + i]) & 255; col[i * 4 + a] = cc[a];
    }
    pos[i * 4 + 3] = b[9 * n + i]; col[i * 4 + 3] = 255;
  }
  const group = new Uint16Array(n); let k = head.room;   // 0 = the room, 1.. = objects
  head.objects.forEach((o, i) => { group.fill(i + 1, k, k + o.points); k += o.points; });
  return { head, n, pos, col, group, min: head.min, size: head.max.map((v, a) => v - head.min[a]), frame: makeFrame(head.origin, head.cos, head.sin) };
}

/** Without a baked file: the plain scan, its points given to the objects whose cells they lie in (no filled holes, no edges). */
export function fromScan(xyz, rgb, meta, collisions, floorS) {
  const n = xyz.length / 3, frame = frameOf(meta), L = new Float32Array(n * 3), min = [1e9, 1e9, 1e9], max = [-1e9, -1e9, -1e9];
  for (let i = 0; i < n; i++) { const p = frame.toL(xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]); for (let a = 0; a < 3; a++) { L[i * 3 + a] = p[a]; min[a] = Math.min(min[a], p[a]); max[a] = Math.max(max[a], p[a]); } }
  const size = max.map((v, a) => Math.max(1, v - min[a]) * 1.0001), pos = new Uint16Array(n * 4), col = new Uint8Array(n * 4), group = new Uint16Array(n);
  for (let i = 0; i < n; i++) for (let a = 0; a < 3; a++) { pos[i * 4 + a] = clamp(Math.floor((L[i * 3 + a] - min[a]) / size[a] * 16384), 0, 16383); col[i * 4 + a] = rgb ? rgb[i * 3 + a] : 150; }
  const list = ((collisions && collisions.collisions) || []).filter((c) => c.cells && c.cells.length >= 3), owner = new Map(), key = (x, y, z) => (x + 4096) * 67108864 + (y + 4096) * 8192 + z + 4096;
  list.forEach((c, k) => { const v = voxelOf(collisions, c), r = v / VOXEL; for (let i = 0; i + 2 < c.cells.length; i += 3) owner.set(key(...[0, 1, 2].map((a) => Math.floor((c.cells[i + a] + 0.5) * r))), k + 1); });
  for (let i = 0; i < n; i++) group[i] = owner.get(key(Math.floor(xyz[i * 3] / VOXEL), Math.floor(xyz[i * 3 + 1] / VOXEL), Math.floor(xyz[i * 3 + 2] / VOXEL))) || 0;
  return { head: { floor: frame.toL(0, floorS, 0)[2], boundsMin: min, boundsMax: max, objects: list.map((c) => ({ id: c.id, name: c.name || c.label, guess: '', shell: /^(벽|바닥|천장)/.test(c.name || '') })) }, n, pos, col, group, min, size, frame, plain: true };
}

/** The order the points are drawn in: shuffled, so that any first part of them is the whole room, only thinner. */
export function shuffle(d) {
  const idx = new Uint32Array(d.n); for (let i = 0; i < d.n; i++) idx[i] = i;
  let s = 20261227; for (let i = d.n - 1; i > 0; i--) { s = (Math.imul(s, 1664525) + 1013904223) >>> 0; const j = Math.floor(s / 4294967296 * (i + 1)), t = idx[i]; idx[i] = idx[j]; idx[j] = t; }
  const pos = new Uint16Array(d.n * 4), col = new Uint8Array(d.n * 4);
  for (let i = 0; i < d.n; i++) { const a = i * 4, b = idx[i] * 4; for (let k = 0; k < 4; k++) { pos[a + k] = d.pos[b + k]; col[a + k] = d.col[b + k]; } }
  return { pos, col, idx };
}

/** The dust over the room: one grid, how bare each cell is now and has ever been (FRevealVolume). */
export class RevealVolume {
  constructor(min, max, maxVoxels) {
    const sz = max.map((v, a) => Math.max(10, v - min[a])); let c = Math.max(2.5, Math.cbrt(sz[0] * sz[1] * sz[2] / Math.max(1000, maxVoxels)));
    for (;; c *= 1.03) { this.n = sz.map((v) => Math.max(1, Math.ceil(v / c))); if (this.n[0] * this.n[1] * this.n[2] <= maxVoxels) break; }
    this.min = [...min]; this.cell = c; this.count = this.n[0] * this.n[1] * this.n[2];
    this.tex = new Uint8Array(this.count * 2); this.now = new Float32Array(this.count); this.touch = new Float32Array(this.count).fill(-1e9);
    this.active = []; this.lo = 0; this.hi = this.n[2] - 1;
  }
  at(p) { const g = [0, 1, 2].map((a) => Math.floor((p[a] - this.min[a]) / this.cell)); return g.some((v, a) => v < 0 || v >= this.n[a]) ? -1 : g[0] + this.n[0] * (g[1] + this.n[1] * g[2]); }
  put(i, v) { this.now[i] = v; const b = Math.round(clamp(v, 0, 1) * 255), z = Math.floor(i / (this.n[0] * this.n[1])); this.tex[i * 2] = b; if (b > this.tex[i * 2 + 1]) this.tex[i * 2 + 1] = b; if (z < this.lo) this.lo = z; if (z > this.hi) this.hi = z; }
  raise(i, t, k) { const v = this.now[i]; if (v >= 1 || t <= v) return; if (v <= 0) this.active.push(i); this.put(i, Math.min(t, v + (t - v) * k + 0.004)); }
  sweep(h, radius, dt, rate, time) {
    if (radius <= 0) return;
    const hold = Math.min(radius * 1.6, radius + 25), k = 1 - Math.exp(-rate * dt), c = this.cell, [nx, ny, nz] = this.n, m = this.min;
    const a = [0, 1, 2].map((q) => Math.max(0, Math.floor((h[q] - hold - m[q]) / c))), b = [0, 1, 2].map((q) => Math.min(this.n[q] - 1, Math.floor((h[q] + hold - m[q]) / c)));
    for (let z = a[2]; z <= b[2]; z++) for (let y = a[1]; y <= b[1]; y++) {
      const yz = (m[2] + (z + 0.5) * c - h[2]) ** 2 + (m[1] + (y + 0.5) * c - h[1]) ** 2; if (yz >= hold * hold) continue;
      for (let x = a[0], i = x + nx * (y + ny * z); x <= b[0]; x++, i++) {
        const d2 = yz + (m[0] + (x + 0.5) * c - h[0]) ** 2; if (d2 >= hold * hold) continue;
        this.touch[i] = time; if (d2 < radius * radius && this.now[i] < 1) this.raise(i, 1 - smooth(radius * 0.55, radius, Math.sqrt(d2)), k);
      }
    }
  }
  sweepOf(voxels, h, radius, dt, rate, time) {
    const k = 1 - Math.exp(-rate * dt), c = this.cell, [nx, ny] = this.n;
    for (const i of voxels) {
      const x = i % nx, y = Math.floor(i / nx) % ny, z = Math.floor(i / (nx * ny));
      const d = Math.hypot(this.min[0] + (x + 0.5) * c - h[0], this.min[1] + (y + 0.5) * c - h[1], this.min[2] + (z + 0.5) * c - h[2]);
      if (d < radius) { this.touch[i] = time; this.raise(i, 1 - smooth(radius * 0.8, radius, d), k); }
    }
  }
  settle(dt, seconds, delay, time) {
    const d = dt / Math.max(0.1, seconds);
    for (let q = this.active.length - 1; q >= 0; q--) {
      const i = this.active[q]; if (time - this.touch[i] < delay) continue;
      this.put(i, Math.max(0, this.now[i] - d)); if (this.now[i] <= 0) { this.active[q] = this.active[this.active.length - 1]; this.active.pop(); }
    }
  }
  clear() { this.tex.fill(0); this.now.fill(0); this.touch.fill(-1e9); this.active = []; this.lo = 0; this.hi = this.n[2] - 1; }
  share(voxels) { let b = 0; for (const i of voxels) if (this.tex[i * 2 + 1] > 127) b++; return voxels.length ? b / voxels.length : 0; }
  takeDirty() { if (this.hi < this.lo) return null; const r = [this.lo, this.hi]; this.lo = this.n[2]; this.hi = -1; return r; }
}

/** The objects of the collision file in L, with what the exhibition keeps about each. The user's file is only read. */
export function makeObjects(file, d) {
  const out = [];
  for (const c of (file && file.collisions) || []) {
    if (!c.cells || c.cells.length < 3) continue;
    const v = voxelOf(file, c), n = Math.floor(c.cells.length / 3), cells = new Float32Array(n * 3), lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9];
    for (let i = 0; i < n; i++) { const p = d.frame.toL((c.cells[i * 3] + 0.5) * v, (c.cells[i * 3 + 1] + 0.5) * v, (c.cells[i * 3 + 2] + 0.5) * v); for (let a = 0; a < 3; a++) { cells[i * 3 + a] = p[a]; lo[a] = Math.min(lo[a], p[a]); hi[a] = Math.max(hi[a], p[a]); } }
    const k = d.head.objects.findIndex((o) => o.id === c.id), h = d.head.objects[k] || {}, name = c.name || c.label || '사물';
    out.push({ id: c.id, c, name: h.guess ? `${h.guess} (예측)` : name, label: c.label || name, plainName: name, shell: h.shell ?? /^(벽|바닥|천장)/.test(name), group: k + 1, cells, r: v * 50, lo, hi,
      min: h.min || lo, max: h.max || hi, centre: lo.map((q, a) => (q + hi[a]) / 2), voxels: [], handD: 1e12, near: [...lo], nearSec: 0, contactSec: 0, nearSince: -1, share: 0, held: false, lit: false, litAt: -1e9, touching: false, struck: -1e9, gain: 0 });
  }
  return out;
}
/** Hand to the object's surface (cm) and its nearest cell; further than `far` only roughly. */
export function measure(o, h, far = 330) {
  let q = 0; for (let a = 0; a < 3; a++) q += Math.max(o.lo[a] - h[a], 0, h[a] - o.hi[a]) ** 2;
  if (q > far * far) { o.handD = Math.sqrt(q); return; }
  const c = o.cells; let best = Infinity, at = 0;
  for (let i = 0; i < c.length; i += 3) { const x = c[i] - h[0], y = c[i + 1] - h[1], z = c[i + 2] - h[2], e = x * x + y * y + z * z; if (e < best) { best = e; at = i; } }
  o.handD = Math.max(0, Math.sqrt(best) - o.r); o.near = [c[at], c[at + 1], c[at + 2]];
}
/** Where a new visitor stands: near the middle of the room, away from the objects (so the picture starts with the whole room). */
export function standSpot(objs, lo, hi, floor) {
  let best = [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, floor + 115], bs = -Infinity; const c = [...best], list = objs.filter((x) => !x.shell).map((x) => ({ ...x }));
  for (let i = 0; i < 9; i++) for (let j = 0; j < 9; j++) {
    const p = [lo[0] + (hi[0] - lo[0]) * (0.18 + 0.08 * i), lo[1] + (hi[1] - lo[1]) * (0.18 + 0.08 * j), c[2]]; let near = 100;
    for (const x of list) { measure(x, p, 100); near = Math.min(near, x.handD); } const s = near - 0.12 * dist(p, c); if (s > bs) { bs = s; best = p; }
  }
  return best;
}
/** Where a visitor's hand goes on an object: a cell seen from `from` at a hand's height, and the way out from it. */
export function handSpot(o, from, floor) {
  const c = o.cells, zs = []; for (let i = 2; i < c.length; i += 3) zs.push(c[i]);
  zs.sort((a, b) => a - b); const lo = zs[Math.floor(zs.length * 0.3)]; let best = 0, bd = Infinity;
  for (let i = 0; i < c.length; i += 3) { if (c[i + 2] < lo) continue; const e = Math.hypot(c[i] - from[0], c[i + 1] - from[1]) + Math.abs(c[i + 2] - floor - 100) * 0.5; if (e < bd) { bd = e; best = i; } }
  const cell = [c[best], c[best + 1], c[best + 2]], dx = from[0] - cell[0], dy = from[1] - cell[1], l = Math.hypot(dx, dy) || 1;
  return { cell, out: [dx / l, dy / l, 0] };
}
