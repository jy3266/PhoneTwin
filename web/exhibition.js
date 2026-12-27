// 전시: what Unreal's exhibition mode shows, on the web page (APhoneTwinScanActor's Exh* functions, same names and numbers).
// The scan lies under grey dust; where the hand goes the points get their colour back, a touch sends light slowly out from the spot,
// staying at an object fills the picture (the object alone lit, squares of colour drifting, a shallow focus), what was left settles
// under dust again. Waiting -> visiting -> after the visit (what was touched, the walk).
import * as THREE from 'three';
import { UnrealBloomPass } from 'three/addons/postprocessing/UnrealBloomPass.js';
import { distanceGain } from './collision_core.js';
import { clamp, lerp, smooth, dist, parseBake, fromScan, shuffle, RevealVolume, makeObjects, measure, handSpot, standSpot } from './exhibition_core.js';
import * as SH from './exhibition_shaders.js';

const V = { zoom: 45, start: 14, radius: 34, grow: 2.5, refillDelay: 1.2, refill: 7, lineRange: 320, endSeconds: 3, lightRadius: 340, airDust: 28000, surfaceDust: 6000, dustBright: 0.05, dustLit: 1.2, orbit: 4,
  dustCm: 0.55, bareCm: 0.62, grainCm: 0.2, formShade: 1, formEdges: 1, focusLight: 1, depthShade: 90, fullSeconds: 4.5, fullRadius: 120, fullGlow: 0.8, fullSat: 0.6, fullContrast: 0.12, fullTone: 0.75, bits: 120000, bitsDrift: 75, bitsSize: 1, bitsGain: 1.8,
  dream: 1, shineShare: 0.01, shineGain: 7, scatter: 6, focusStop: 0.6, dust: 0.24, dustNear: 0.3, gain: 1.35, gamma: 1, edge: 0.6, stir: 0.12,
  contact: 4, touchAt: 12, touchReach: 260, touchSeconds: 12, touchLinger: 5, touchGain: 1, touchRepeat: 4, sounds: 6, bloom: 0.08, exposure: 0.82 };
const interp = (a, b, dt, s) => a + (b - a) * Math.min(1, dt * s), interp3 = (a, b, dt, s) => a.map((v, i) => interp(v, b[i], dt, s));
const toward = (a, b, step) => (a < b ? Math.min(b, a + step) : Math.max(b, a - step));
const D = Math.PI / 180;

export function createExhibition(o) {
  // o: { renderer, scene, stage, isTouch, toast, gated() }
  const { renderer, stage, isTouch } = o, gl = renderer.getContext();
  const st = { on: false, ready: false, phase: 'waiting', review: 0, fade: 0, full: 0, zoom: 0, sweep: 0, focus: -1, focusSeen: 0, focusMid: null, focusHalf: null, seenSince: -1, lostSince: -1, t0: 0, t1: 0, path: [], pathAcc: 0,
    light: null, hand: [0, 0, 0], tracking: false, info: innerWidth > 700, preview: false, yaw: -135, dist: 1.25, time: 0, sound: true, camAuto: true, plain: false, waves: [0, 1, 2, 3].map(() => ({ at: [0, 0, 0], t: -1e9, amp: 0 })), nextWave: 0, count: 0, budget: 0 };
  let d = null, objs = [], vol = null, occ = null, objOcc = null, revTex = null, cam = null, serial = 0;

  // ------------------------------------------------------------ what is drawn
  const root = new THREE.Group(); root.matrixAutoUpdate = false; root.visible = false; o.scene.add(root);
  const v4 = (x = 0, y = 0, z = 0, w = 0) => ({ value: new THREE.Vector4(x, y, z, w) });
  const U = { uRev: { value: null }, uRV0: v4(0, 0, 0, 4), uRVN: { value: new THREE.Vector3(1, 1, 1) }, uEA: v4(), uEB: v4(), uEL: v4(), uEH: v4(), uEG: v4(), uEX: v4(), uEF: v4(), uFB: v4(), uFH: { value: new THREE.Vector3() }, uEP: v4(), uBB: v4(),
    uW: { value: [0, 1, 2, 3].map(() => new THREE.Vector4(0, 0, 0, -1)) }, uWA: v4(), uWP: v4(V.touchReach, V.touchSeconds, V.touchLinger, V.touchGain), uPx: { value: 1000 }, uCam: { value: new THREE.Vector3() },
    uQMin: { value: new THREE.Vector3() }, uQSize: { value: new THREE.Vector3(1, 1, 1) }, uDL: v4(), uDH: v4(), uDT: v4(), uDX: v4(), uLightAt: { value: new THREE.Vector3() } };
  const mat = (vs, fs, extra = {}) => new THREE.RawShaderMaterial({ glslVersion: THREE.GLSL3, uniforms: U, vertexShader: vs, fragmentShader: fs, ...extra });
  const pointsMat = mat(SH.POINTS_VS, SH.POINTS_FS), bitsMat = mat(SH.BITS_VS, SH.BITS_FS), motesMat = mat(SH.MOTES_VS, SH.MOTES_FS, { transparent: true, blending: THREE.CustomBlending, blendSrc: THREE.OneFactor, blendDst: THREE.OneFactor, depthWrite: false });
  let points = null, bits = null, motes = null, halo = null;
  function add(attrs, material) {
    const g = new THREE.BufferGeometry(); for (const [k, a] of Object.entries(attrs)) g.setAttribute(k, a);
    g.boundingSphere = new THREE.Sphere(new THREE.Vector3(), 1e6); const p = new THREE.Points(g, material); p.frustumCulled = false; p.matrixAutoUpdate = false; root.add(p); return p;
  }
  function drop(p) { if (p) { root.remove(p); p.geometry.dispose(); } }

  // ------------------------------------------------------------ the picture after the points
  const quadScene = new THREE.Scene(), quadCam = new THREE.Camera(), quad = new THREE.Mesh(new THREE.BufferGeometry().setAttribute('position', new THREE.BufferAttribute(new Float32Array([-1, -1, 0, 3, -1, 0, -1, 3, 0]), 3)));
  quad.frustumCulled = false; quadScene.add(quad);
  const t1 = () => ({ value: null }), v2 = () => ({ value: new THREE.Vector2() });
  const pass = (fs, uniforms) => new THREE.RawShaderMaterial({ glslVersion: THREE.GLSL3, uniforms, vertexShader: SH.FULL_VS, fragmentShader: fs, depthTest: false, depthWrite: false });
  const uCoc = v4(1, 0, 0.028, 0.04), P = {
    shade: pass(SH.SHADE_FS, { uCol: t1(), uDepth: t1(), uNF: v2(), uTexel: v2(), uED: v4() }), half: pass(SH.HALF_FS, { uCol: t1(), uTexel: v2(), uCoc }),
    bokeh: pass(SH.BOKEH_FS, { uHalf: t1(), uMax: { value: 0.03 }, uAspect: { value: 1 }, uTaps: { value: isTouch ? 28 : 72 }, uLod: { value: isTouch ? 2.6 : 2 } }),
    focus: pass(SH.FOCUS_FS, { uCol: t1(), uBlur: t1(), uTexel: v2(), uWidth: { value: 1 }, uOn: { value: 0 }, uCoc }), film: pass(SH.FILM_FS, { uCol: t1(), uFilm: v4(), uAspect: { value: 1 }, uGain: { value: V.exposure } }) };
  const HF = { type: THREE.HalfFloatType, format: THREE.RGBAFormat, depthBuffer: false, minFilter: THREE.LinearFilter, magFilter: THREE.LinearFilter };
  let rt = null, bloom = null, scale = 1;
  function resize() {
    const w = Math.max(2, stage.clientWidth), h = Math.max(2, stage.clientHeight), want = Math.min(devicePixelRatio || 1, 2), k = Math.min(want, Math.sqrt((isTouch ? 9e5 : 2.6e6) / (w * h))) * scale;
    const W = Math.max(2, Math.round(w * k)), H = Math.max(2, Math.round(h * k)); if (rt && rt.W === W && rt.H === H) return;
    if (rt) for (const t of [rt.scene, rt.shade, rt.half, rt.blur, rt.out]) t.dispose();
    const full = (e) => new THREE.WebGLRenderTarget(W, H, { ...HF, ...e }), hw = Math.max(1, W >> 1), hh = Math.max(1, H >> 1);
    rt = { W, H, scene: full({ depthBuffer: true, depthTexture: new THREE.DepthTexture(W, H, THREE.UnsignedIntType), magFilter: THREE.NearestFilter, minFilter: THREE.NearestFilter }), shade: full({ minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter }),
      half: new THREE.WebGLRenderTarget(hw, hh, { ...HF, generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter }), blur: new THREE.WebGLRenderTarget(hw, hh, HF), out: full() };
    if (!bloom) bloom = new UnrealBloomPass(new THREE.Vector2(W, H), V.bloom, 0.8, 1); bloom.setSize(W, H);
  }
  function draw(m, target) { quad.material = m; renderer.setRenderTarget(target); renderer.render(quadScene, quadCam); }
  function render(camera) {
    resize(); const auto = renderer.autoClear; renderer.autoClear = true;
    U.uPx.value = rt.H / (2 * Math.tan(camera.fov * D / 2));
    renderer.setRenderTarget(rt.scene); renderer.render(o.scene, camera);
    const tx = [1 / rt.W, 1 / rt.H], full = shown(), fe = smooth(0, 1, st.full) * st.zoom;
    let u = P.shade.uniforms; u.uCol.value = rt.scene.texture; u.uDepth.value = rt.scene.depthTexture; u.uNF.value.set(camera.near, camera.far); u.uTexel.value.set(...tx); u.uED.value.set(V.depthShade * (1 - 0.4 * full * V.dream), 1.5 * Math.max(1, rt.H / 1080), 1, full);
    draw(P.shade, rt.shade);
    // the lens: focal length from the field of view, wide open at full interaction
    const tanH = Math.tan(camera.fov * D / 2) * camera.aspect, f = 18 / tanH, Df = Math.max(300, st.focusDist * 10), stop = Math.exp(lerp(Math.log(V.focusStop * 5), lerp(Math.log(V.focusStop * 5), Math.log(V.focusStop), fe), st.zoom));
    const k = st.camAuto ? f * f / (stop * (Df - f)) / 72 : 0; uCoc.value.set(Df / 1000, k, 0.028, 0.04);
    const most = Math.min(0.04, k * Math.max(1, Df / 400 - 1)), on = most * rt.W > 0.8;
    if (on) {
      u = P.half.uniforms; u.uCol.value = rt.shade.texture; u.uTexel.value.set(...tx); draw(P.half, rt.half);
      u = P.bokeh.uniforms; u.uHalf.value = rt.half.texture; u.uMax.value = most; u.uAspect.value = rt.W / rt.H; draw(P.bokeh, rt.blur);
    }
    u = P.focus.uniforms; u.uCol.value = rt.shade.texture; u.uBlur.value = rt.blur.texture; u.uTexel.value.set(...tx); u.uWidth.value = rt.W; u.uOn.value = on ? 1 : 0; draw(P.focus, rt.out);
    if (st.bloom !== false) { bloom.threshold = lerp(1, 0.5, fe); bloom.strength = V.bloom * lerp(1.5, 2.6, fe); renderer.setRenderTarget(null); bloom.render(renderer, null, rt.out, 0, false); }
    u = P.film.uniforms; u.uCol.value = rt.out.texture; u.uFilm.value.set(0.7 * fe, 0.75, 0.12, st.time); u.uAspect.value = rt.W / rt.H; draw(P.film, null);
    renderer.autoClear = auto;
  }

  // ------------------------------------------------------------ a scan
  async function load(id, scan, meta, collisions) {
    const mine = ++serial; st.ready = false; let next;
    try {
      const r = await fetch(`web_scans/${encodeURIComponent(id)}.exh`, { cache: 'no-cache' }); if (!r.ok) throw new Error(`${r.status}`);
      let buf = await r.arrayBuffer(); const h = new Uint8Array(buf, 0, 2);
      if (h[0] === 0x1f && h[1] === 0x8b) buf = await new Response(new Blob([buf]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
      next = parseBake(buf);
    } catch (err) { console.info(`전시: ${id}.exh 없음 → 스캔 점 그대로 (${err.message})`); next = fromScan(scan.xyz, scan.rgb, meta, collisions, scan.floorY); }
    if (mine !== serial) return;
    show(next, collisions);
  }
  function show(next, collisions) {
    d = next; st.plain = !!d.plain; for (const p of [points, bits, motes, halo]) drop(p); if (revTex) revTex.dispose();
    objs.forEach(silence); objs = makeObjects(collisions, d);
    const lo = d.head.boundsMin, hi = d.head.boundsMax, fl = d.head.floor; d.floor = fl; d.lo = lo; d.hi = hi; d.centre = lo.map((v, a) => (v + hi[a]) / 2); d.stand = standSpot(objs, lo, hi, fl);
    vol = new RevealVolume(lo.map((v) => v - 60), hi.map((v) => v + 60), isTouch ? 3e5 : 1.5e6);
    revTex = new THREE.Data3DTexture(vol.tex, ...vol.n); revTex.format = THREE.RGFormat; revTex.type = THREE.UnsignedByteType; revTex.minFilter = revTex.magFilter = THREE.LinearFilter; revTex.unpackAlignment = 1; revTex.needsUpdate = true;
    U.uRev.value = revTex; U.uRV0.value.set(...vol.min, vol.cell); U.uRVN.value.set(...vol.n); vol.takeDirty();
    // which cells of the dust grid hold points, and whose
    occ = new Uint8Array(vol.count); objOcc = new Uint8Array(vol.count);
    const at = (i) => [0, 1, 2].map((a) => d.min[a] + (d.pos[i * 4 + a] + 0.5) / 16384 * d.size[a]), byGroup = new Map(objs.map((x) => [x.group, x])), seen = new Map(objs.map((x) => [x.group, new Set()])), q = d.size.map((v) => v / 16384 / vol.cell), b = d.min.map((v, a) => (v - vol.min[a]) / vol.cell), [nx, ny, nz] = vol.n;
    for (let i = 0; i < d.n; i++) {
      const x = Math.floor(b[0] + (d.pos[i * 4] + 0.5) * q[0]), y = Math.floor(b[1] + (d.pos[i * 4 + 1] + 0.5) * q[1]), z = Math.floor(b[2] + (d.pos[i * 4 + 2] + 0.5) * q[2]); if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz) continue;
      const v = x + nx * (y + ny * z); occ[v] = 1; const g = d.group[i]; if (g && seen.has(g)) { seen.get(g).add(v); if (!byGroup.get(g).shell) objOcc[v] = 1; }
    }
    for (const x of objs) x.voxels = Uint32Array.from(seen.get(x.group) || []);
    const s = shuffle(d);
    points = add({ position: new THREE.BufferAttribute(s.pos, 4), aColor: new THREE.BufferAttribute(s.col, 4, true) }, pointsMat);
    U.uQMin.value.set(...d.min); U.uQSize.value.set(...d.size); st.budget = Math.min(d.n, isTouch ? 260000 : 1200000); points.geometry.setDrawRange(0, st.budget);
    // motes: in the air, on the objects, and the visitor's light
    const rnd = Math.random, air = isTouch ? 9000 : V.airDust, surf = isTouch ? 2000 : V.surfaceDust, mp = [], mo = [], ms = [], top = Math.max(hi[2], fl + 240);
    for (let i = 0; i < air; i++) { mp.push(lerp(lo[0] - 60, hi[0] + 60, rnd()), lerp(lo[1] - 60, hi[1] + 60, rnd()), lerp(fl + 3, top, rnd())); mo.push(0, 0, 1); ms.push(rnd(), 0); }
    const outOf = (p, up) => { const v = [d.centre[0] - p[0], d.centre[1] - p[1], (d.centre[2] - p[2]) * 0.3], l = Math.hypot(...v) || 1; const w = [v[0] / l, v[1] / l, v[2] / l + up], m = Math.hypot(...w) || 1; return w.map((c) => c / m); };
    for (let i = 0, t = 0; i < surf && t < surf * 20 && d.n; t++) { const k = Math.floor(rnd() * d.n), g = byGroup.get(d.group[k]); if (!g || g.shell) continue; const p = at(k), n = outOf(p, 0.55); mp.push(...p.map((v, a) => v + n[a] * 0.8)); mo.push(...n); ms.push(rnd(), 1); i++; }
    const f = (a, n) => new THREE.BufferAttribute(new Float32Array(a), n);
    motes = add({ position: f(mp, 3), aOut: f(mo, 3), aSd: f(ms, 2) }, motesMat); halo = add({ position: f([0, 0, 0], 3), aOut: f([0, 0, 1], 3), aSd: f([0.5, 2], 2) }, motesMat); motes.renderOrder = 5; halo.renderOrder = 6;
    // squares that come loose at the fullest: a light or strong colour only
    const nb = isTouch ? 30000 : V.bits, bp = new Float32Array(nb * 3), bo = new Float32Array(nb * 3), bc = new Uint8Array(nb * 4), bs = new Float32Array(nb * 2);
    for (let i = 0; i < nb && d.n; i++) {
      const pick = rnd(), kind = pick < 0.0008 ? 2 : pick < 0.012 ? 1 : 0; let k = 0;
      for (let t = 0; t < 8; t++) { k = Math.floor(rnd() * d.n); if (Math.max(d.col[k * 4], d.col[k * 4 + 1], d.col[k * 4 + 2]) >= (kind ? 120 : 80)) break; }
      const p = at(k); bp.set(p, i * 3); bo.set(outOf(p, 0.55), i * 3); bc.set(d.col.subarray(k * 4, k * 4 + 4), i * 4); bs[i * 2] = rnd(); bs[i * 2 + 1] = kind;
    }
    bits = add({ position: new THREE.BufferAttribute(bp, 3), aOut: new THREE.BufferAttribute(bo, 3), aColor: new THREE.BufferAttribute(bc, 4, true), aSd: new THREE.BufferAttribute(bs, 2) }, bitsMat);
    root.matrix.fromArray(d.frame.matrix); root.matrixWorldNeedsUpdate = true;
    Object.assign(st, { ready: true, phase: 'waiting', focus: -1, full: 0, light: null, seenSince: -1, lostSince: -1, path: [], focusHalf: null, review: 0, fade: 0, zoom: 0, focusPt: null }); cam = null; demo = null; own = null;
    st.waves.forEach((w) => { w.amp = 0; }); st.count = d.n;
  }
  function upload() {
    const r = vol.takeDirty(); if (!r) return; const tex = renderer.properties.get(revTex).__webglTexture; if (!tex) { revTex.needsUpdate = true; return; }
    const [nx, ny] = vol.n; renderer.state.activeTexture(gl.TEXTURE0); renderer.state.bindTexture(gl.TEXTURE_3D, tex); gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1); gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false); gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.texSubImage3D(gl.TEXTURE_3D, 0, 0, 0, r[0], nx, ny, r[1] - r[0] + 1, gl.RG, gl.UNSIGNED_BYTE, vol.tex, r[0] * nx * ny * 2);
  }

  // ------------------------------------------------------------ the visit
  const touched = (x) => x.contactSec > 0.2 || (x.share > 0.02 && x.nearSec > 0.5);
  const seconds = () => (st.phase === 'visiting' ? st.time - st.t0 : st.phase === 'review' ? st.t1 - st.t0 : 0);
  const shown = () => Math.max(smooth(0, 1, st.full), 0.6 * st.review);
  function startVisit() {
    if (!st.ready) return;
    Object.assign(st, { phase: 'visiting', t0: st.time, t1: st.time, path: [], focus: -1, full: 0 }); st.waves.forEach((w) => { if (st.time - w.t > 1) w.amp = 0; });
    for (const x of objs) Object.assign(x, { nearSec: 0, contactSec: 0, nearSince: -1, share: 0, held: false }); vol.clear();
  }
  function endVisit() {
    if (st.phase !== 'visiting') return;
    Object.assign(st, { phase: 'review', t1: st.lostSince >= 0 ? st.lostSince : st.time, focus: -1 }); for (const x of objs) if (!x.shell) x.share = vol.share(x.voxels);
  }
  function front() { let f = 0; for (const w of st.waves) { const a = st.time - w.t; if (w.amp > 0 && a >= 0 && a < V.touchSeconds) f = Math.max(f, V.touchReach * (a / V.touchSeconds) ** (1 / 1.15)); } return f; }
  function wave(at, amp) { st.waves[st.nextWave] = { at: [...at], t: st.time, amp }; st.nextWave = (st.nextWave + 1) % 4; }

  let sweepDt = 0, shareT = 0;
  function dust(dt) {
    const visit = st.phase === 'visiting' && st.tracking, now = st.time; let sweep = 0, radius = V.start, at = false, held = false;
    for (const x of objs) {
      if (x.shell) continue; const dd = visit ? x.handD : 1e12;
      if (dd < V.zoom) { if (x.nearSince < 0) x.nearSince = now; x.nearSec += dt; } else x.nearSince = -1;
      if (dd <= V.contact) x.contactSec += dt;
      const r = lerp(V.start, V.radius, x.nearSince < 0 ? 0 : clamp((now - x.nearSince) / V.grow, 0, 1)); radius = Math.max(radius, r);
      if (dd < r) { sweep = 1; at = true; if (x.lit) x.held = true; held = held || x.held; } else x.held = false;
    }
    st.full = clamp(st.full + (at && held ? dt / V.fullSeconds : -dt / 3), 0, 1);
    const ease = smooth(0, 1, st.full); if (at) radius = lerp(radius, Math.max(radius, V.fullRadius), ease);
    const f = front(); if (f > 0) radius = Math.min(radius, Math.max(V.radius, f));   // the dust comes off as far as the light has spread
    if (visit && !sweep) { const r = Math.ceil(radius / vol.cell); near: for (let k = -r; k <= r; k++) for (let j = -r; j <= r; j++) for (let i = -r; i <= r; i++) { const v = vol.at([st.hand[0] + i * vol.cell, st.hand[1] + j * vol.cell, st.hand[2] + k * vol.cell]); if (v >= 0 && occ[v] && i * i + j * j + k * k <= r * r) { sweep = 1; break near; } } }
    if ((sweepDt += dt) >= 1 / 31) {
      if (visit) vol.sweep(st.hand, radius, sweepDt, 5, now);
      if (at && st.full > 0 && st.focus >= 0) { const x = objs[st.focus], whole = ease * (dist(x.min, x.max) + 40) * 1.25; vol.sweepOf(x.voxels, st.hand, f > 0 ? Math.min(whole, f * 1.1) : whole, sweepDt, 5, now); }
      vol.settle(sweepDt, V.refill, V.refillDelay, now); sweepDt = 0; upload();
    }
    st.sweep = interp(st.sweep, sweep, dt, sweep > st.sweep ? 6 : 1.2);
    if ((shareT += dt) >= 0.25) { shareT = 0; if (st.phase === 'visiting') for (const x of objs) if (!x.shell) x.share = vol.share(x.voxels); }
  }
  // a touch (its light, its chime) and the sounds of what is near
  function touches() {
    const now = st.time;
    for (const x of objs) {
      const dd = st.tracking ? x.handD : 1e12;
      if (dd <= V.touchAt) { if (!x.lit || now - x.litAt >= V.touchRepeat) { wave(x.near, x.lit ? 0.55 : 1); if (own && isTouch && navigator.vibrate) navigator.vibrate(x.lit ? 25 : 55); x.litAt = now; st.last = x.name; } x.lit = true; } else if (dd > V.touchAt + 5) x.lit = false;
    }
    const near = objs.filter((x) => st.tracking && !x.c.muted && x.handD < (x.c.maxDistance ?? 0.35) * 100).sort((a, b) => a.handD - b.handD).slice(0, V.sounds);
    for (const x of objs) {
      x.gain = near.includes(x) ? distanceGain({ volume: 1, fullDistance: 0.06, maxDistance: 0.35, ...x.c }, x.handD / 100) : 0;
      if (x.gain && st.heading) { const v = [x.centre[0] - st.hand[0], x.centre[1] - st.hand[1]], l = Math.hypot(...v) || 1, fr = (v[0] * st.heading[0] + v[1] * st.heading[1]) / l; if (fr < 0) x.gain *= lerp(1, 0.3, -fr); }
      const t = st.tracking && !x.c.muted && x.handD <= V.contact;
      if (t && now - x.struck > (x.touching ? V.touchRepeat : 0.8)) { chime(x, x.touching ? 0.55 : 1); x.touching = true; x.struck = now; } else if (!st.tracking || x.handD > V.contact + 5) x.touching = false;
      voice(x);
    }
  }

  // ------------------------------------------------------------ sound: the editor's files, else the calm synth (after a tap or a key)
  let ac = null, master = null, worklet = null; const files = new Map();
  function wake() {
    if (ac) { if (ac.state === 'suspended') ac.resume(); return; } if (!window.AudioContext) return;
    ac = new AudioContext(); master = ac.createGain(); master.connect(ac.destination); mute();
    if (ac.audioWorklet) worklet = ac.audioWorklet.addModule('web/calm_worklet.js').then(() => true, () => false);
  }
  function mute() { if (master) master.gain.setTargetAtTime(st.on && st.sound && !document.hidden ? 1 : 0, ac.currentTime, 0.08); }
  document.addEventListener('visibilitychange', mute);
  for (const e of ['pointerdown', 'keydown']) addEventListener(e, () => { if (st.on) wake(); }, { passive: true });
  function file(name) { if (!files.has(name)) files.set(name, fetch(`web_scans/sounds/${encodeURIComponent(name)}`).then((r) => { if (!r.ok) throw new Error(r.status); return r.arrayBuffer(); }).then((b) => ac.decodeAudioData(b)).catch(() => null)); return files.get(name); }
  function calm(x) { if (x.calm !== undefined || !worklet) return x.calm; x.calm = null; worklet.then((ok) => { if (!ok || x.gone) return; x.calm = new AudioWorkletNode(ac, 'pt-calm', { numberOfInputs: 0, outputChannelCount: [1], processorOptions: { label: x.label } }); x.calm.connect(master); }); return null; }
  function voice(x) {
    if (!ac || ac.state !== 'running') return;
    if (x.c.nearSound) {
      if (x.gain > 0.01 && !x.loop) { x.loop = 'loading'; file(x.c.nearSound).then((b) => { if (!b || x.gone) return; const s = ac.createBufferSource(), g = ac.createGain(); s.buffer = b; s.loop = true; g.gain.value = 0; s.connect(g).connect(master); s.start(); x.loop = { s, g }; }); }
      if (x.loop && x.loop.g) { x.loop.g.gain.setTargetAtTime(x.gain, ac.currentTime, 0.06); if (x.gain <= 0.01) { if (!x.quiet) x.quiet = st.time; else if (st.time - x.quiet > 2) { x.loop.s.stop(); x.loop = null; x.quiet = 0; } } else x.quiet = 0; }
    } else if (x.gain > 0.005 || x.calm) { const c = calm(x); if (c && Math.abs((x.sent || 0) - x.gain) > 0.004) { x.sent = x.gain < 0.005 ? 0 : x.gain; c.port.postMessage({ near: x.sent }); } }
  }
  function chime(x, amp) {
    if (!ac || ac.state !== 'running') return;
    if (x.c.touchSound) file(x.c.touchSound).then((b) => { if (!b) return; const s = ac.createBufferSource(), g = ac.createGain(); s.buffer = b; g.gain.value = amp * (x.c.volume ?? 1); s.connect(g).connect(master); s.start(); });
    else { const c = calm(x); if (c) c.port.postMessage({ touch: amp }); }
  }
  function silence(x) { x.gone = true; if (x.loop && x.loop.s) x.loop.s.stop(); if (x.calm) { x.calm.port.postMessage({ stop: true }); x.calm.disconnect(); } }

  // ------------------------------------------------------------ who moves the hand when no real person is tracked
  // demo: a visitor that walks up to object after object, holds the hand there, leaves (tools/exhibition_sim.py). own: the page's user.
  let demo = null, own = null;
  function planDemo() {
    const c = d.stand, keys = [[0, c, null]]; let t = 0, p = c;
    const list = objs.filter((x) => !x.shell && x.plainName !== '문' && x.cells.length > 300).sort(() => Math.random() - 0.5).slice(0, 4);
    for (const x of list) {
      const s = handSpot(x, c, d.floor), hand = s.cell.map((v, a) => v + s.out[a] * (x.r + 3.5) + (a === 2 ? 2 : 0)), near = [s.cell[0] + s.out[0] * 65, s.cell[1] + s.out[1] * 65, d.floor + 115];
      t += Math.max(1, dist(p, near) / 80); keys.push([t, near, null]); t += 1.6; keys.push([t, hand, null]); t += 10; keys.push([t, hand, s]); t += 1.4; keys.push([t, near, null]); p = near;
    }
    if (!list.length) for (let i = 1; i < 9; i++) { t += 3; keys.push([t, [lerp(d.lo[0], d.hi[0], 0.5 + 0.3 * Math.cos(i)), lerp(d.lo[1], d.hi[1], 0.5 + 0.3 * Math.sin(i * 1.7)), d.floor + 100], null]); }
    return { keys, t: 0, end: t, x: list };
  }
  function wipe(p, out, t) { const a = Math.min(1, t) * 9 * Math.sin(t * 1.6); return [p[0] - out[1] * a, p[1] + out[0] * a, p[2] + 5 * Math.min(1, t) * Math.sin(t * 1.28)]; }
  function demoStep(dt) {
    if (!demo) demo = planDemo(); demo.t += dt; if (demo.t > demo.end + 12) demo = planDemo();
    const ks = demo.keys; if (demo.t >= demo.end) return { p: ks[ks.length - 1][1], tracking: false };
    let i = 1; while (ks[i][0] < demo.t) i++; const [ta, a] = ks[i - 1], [tb, b, w] = ks[i]; if (w) return { p: wipe(a, w.out, demo.t - ta), tracking: true };
    const u = smooth(ta, tb, demo.t); return { p: a.map((v, k) => lerp(v, b[k], u)), tracking: true };
  }
  /** The user pointed at the picture: the hand goes to the object there, or to that place on the floor. ray in S. */
  function point(ro, rd, holding) {
    if (!st.ready) return null; const a = d.frame.toL(...ro), q = d.frame.dirL(...rd); let best = Infinity, hit = null, cell = null;
    for (const x of objs) {
      let t0 = 0, t1 = best; for (let k = 0; k < 3; k++) { const i = 1 / (q[k] || 1e-9), u = (x.lo[k] - 3 - a[k]) * i, v = (x.hi[k] + 3 - a[k]) * i; t0 = Math.max(t0, Math.min(u, v)); t1 = Math.min(t1, Math.max(u, v)); } if (t0 > t1) continue;
      const c = x.cells, r2 = (x.r * 1.8) ** 2; for (let i = 0; i < c.length; i += 3) { const e = [c[i] - a[0], c[i + 1] - a[1], c[i + 2] - a[2]], t = e[0] * q[0] + e[1] * q[1] + e[2] * q[2]; if (t < 5 || t >= best) continue; if (e[0] * e[0] + e[1] * e[1] + e[2] * e[2] - t * t < r2) { best = t; hit = x; cell = [c[i], c[i + 1], c[i + 2]]; } }
    }
    const from = st.light || d.centre;
    if (hit) { const v = [a[0] - cell[0], a[1] - cell[1], a[2] - cell[2]], l = Math.hypot(...v) || 1, out = v.map((k) => k / l); own = { p: own ? own.p : [...from], goal: cell.map((k, i) => k + out[i] * (hit.r + 3)), out, at: 0, x: hit }; return hit.shell ? '벽' : hit.name; }
    if (holding || q[2] > -0.02) return null; const t = (d.floor - a[2]) / q[2], g = [a[0] + q[0] * t, a[1] + q[1] * t, d.floor + 115];
    g[0] = clamp(g[0], d.lo[0], d.hi[0]); g[1] = clamp(g[1], d.lo[1], d.hi[1]); own = { p: own ? own.p : [...from], goal: g, out: null, at: 0 }; return '바닥';
  }
  function ownStep(dt) { const g = own.goal, l = dist(own.p, g); if (l > 1.2) { const s = Math.min(l, Math.min(100, 12 + l * 3) * dt); own.p = own.p.map((v, i) => v + (g[i] - v) / l * s); own.at = 0; } else own.at += dt; return { p: own.out ? wipe(own.p, own.out, Math.max(0, own.at - 0.4)) : own.p, tracking: true }; }

  // ------------------------------------------------------------ the camera
  const dir = (pitch, yaw) => [Math.cos(pitch * D) * Math.cos(yaw * D), Math.cos(pitch * D) * Math.sin(yaw * D), Math.sin(pitch * D)];
  function freeWay(from, to) {   // cm from `from` until an object stands in the way (starting inside one is no block)
    const l = dist(from, to), u = to.map((v, i) => (v - from[i]) / l); let out = false;
    for (let s = 5; s <= l; s += 5) { let hit = false; for (const e of [[0, 0, 0], [9, 0, 0], [-9, 0, 0], [0, 9, 0], [0, -9, 0], [0, 0, 9], [0, 0, -9]]) { const v = vol.at([from[0] + u[0] * s + e[0], from[1] + u[1] * s + e[1], from[2] + u[2] * s + e[2]]); if (v >= 0 && objOcc[v]) { hit = true; break; } } if (!hit) out = true; else if (out) return s; }
    return Infinity;
  }
  function camera(c, dt) {
    const sz = d.lo.map((v, a) => d.hi[a] - v), span = Math.max(sz[0], sz[1], 300), x = objs[st.focus], fe = smooth(0, 1, st.full); let aim = d.centre, pos, fov = 55, near = null;
    const portrait = c.aspect < 1 ? 1.2 : 1;
    if (st.phase === 'review') { st.yaw += V.orbit * dt; const r = dir(-52, st.yaw); pos = aim.map((v, i) => v - r[i] * span * st.dist * 1.05 * portrait); }
    else if (x) {
      near = x.near; const mid = x.min.map((v, a) => (v + x.max[a]) / 2), ext = Math.max(...x.max.map((v, a) => (v - x.min[a]) / 2)); aim = near.map((v, i) => lerp((v + st.light[i]) / 2, mid[i], 0.55 * fe));
      let f = [near[0] - st.light[0], near[1] - st.light[1]]; if (f[0] * f[0] + f[1] * f[1] < 25 && cam) f = [cam.aim[0] - cam.pos[0], cam.aim[1] - cam.pos[1]];
      const base = Math.atan2(f[1], f[0]) / D + 14 * fe * Math.sin(st.time * 0.17), far = clamp(Math.min(ext, 70) * 2.4 + 90, 130, 280) * (1 + 0.1 * fe + 0.08 * fe * Math.sin(st.time * 0.13)); let best = -1;
      search: for (const side of [0, 35, -35, 70, -70]) for (const deg of [30, 48, 66]) {
        const ray = dir(-deg, base + side), cand = aim.map((v, i) => v - ray[i] * far), s = freeWay(st.light, cand); let free = far;
        if (s < Infinity) { const l = dist(st.light, cand); free = Math.min(far, dist(aim, st.light.map((v, i) => v + (cand[i] - v) / l * s))); }
        if (free > best + 1) { best = free; pos = aim.map((v, i) => v - ray[i] * Math.max(120, free - 15)); } if (free >= far) break search;
      }
      fov = 44 + 14 * fe * clamp((ext - 70) / 40, 0, 1);
    } else {
      if (st.phase === 'waiting') st.yaw += 2 * dt; const r = dir(-50, st.yaw); if (st.phase === 'visiting' && st.light) aim = [lerp(d.centre[0], st.light[0], 0.4), lerp(d.centre[1], st.light[1], 0.4), d.centre[2]];
      pos = aim.map((v, i) => v - r[i] * span * st.dist * 0.92 * portrait);
    }
    if (!cam) cam = { pos, aim, fov }; const s = x ? 1.7 : 1.1; cam.pos = interp3(cam.pos, pos, dt, s); cam.aim = interp3(cam.aim, aim, dt, s * 1.6); cam.fov = interp(cam.fov, fov, dt, s);
    st.focusPt = st.focusPt ? interp3(st.focusPt, near || cam.aim, dt, near ? 2.5 : 1.5) : cam.aim;
    const l = dist(cam.aim, cam.pos) || 1; st.focusDist = Math.max(30, cam.aim.reduce((q, v, i) => q + (st.focusPt[i] - cam.pos[i]) * (v - cam.pos[i]) / l, 0));
    const tan = Math.tan(cam.fov * D / 2); c.fov = 2 * Math.atan(c.aspect < 1 ? tan * 0.95 : tan / c.aspect) / D; c.near = 0.08; c.far = Math.max(30, span / 100 * 12);
    c.up.set(0, 1, 0); c.position.set(...d.frame.toS(cam.pos)); c.lookAt(...d.frame.toS(cam.aim)); c.rotateZ(-1.6 * D * fe * st.zoom * Math.sin(st.time * 0.21)); c.updateProjectionMatrix();
  }

  // ------------------------------------------------------------ one frame
  const perf = { t: 0, n: 0, wait: 3 };
  /** person: { p: [L cm], tracking, started }; c = the camera (moved here unless another view is chosen). */
  function update(dt, person, c) {
    if (!st.ready) return false; st.time += dt; const now = st.time;
    st.tracking = !!person.tracking; const prev = st.hand; st.hand = person.p;
    const mv = [st.hand[0] - prev[0], st.hand[1] - prev[1]], sp = Math.hypot(...mv) / Math.max(dt, 1e-3) / 100; st.speed = interp(st.speed || 0, Math.min(sp, 3), dt, 4); if (person.heading) st.heading = person.heading; else if (sp > 0.15) st.heading = mv.map((v) => v / (sp * 100 * dt));
    if (st.tracking) { if (!st.light) st.light = [...st.hand]; const k = 1 - Math.exp(-dt / 0.12); st.light = st.light.map((v, i) => lerp(v, st.hand[i], k)); st.lostSince = -1; if (st.seenSince < 0) st.seenSince = now; } else { st.seenSince = -1; if (st.lostSince < 0) st.lostSince = now; }
    st.fade = toward(st.fade, st.tracking ? 1 : 0, 1.2 * dt);
    if (st.phase !== 'visiting' && st.tracking && now - st.seenSince > 0.3) startVisit(); else if (st.phase === 'visiting' && !st.tracking && now - st.lostSince > (person.started ? V.endSeconds : 0.5)) endVisit();
    st.review = toward(st.review, st.phase === 'review' ? 1 : 0, 0.6 * dt);
    if (st.phase === 'visiting' && st.tracking && (st.pathAcc += dt) > 0.25) { st.pathAcc = 0; st.path.push([...st.hand]); }
    for (const x of objs) measure(x, st.hand);
    touches(); dust(dt);
    if (st.phase === 'visiting' && st.tracking) {
      let b = -1, bd = 1e12; objs.forEach((x, i) => { if (!x.shell && x.handD < bd) { bd = x.handD; b = i; } }); const cur = st.focus >= 0 ? objs[st.focus].handD : 1e12;
      if (cur < V.zoom + 20) st.focusSeen = now; if (st.focus >= 0 && now - st.focusSeen > 1.2) st.focus = -1; if (b >= 0 && bd < V.zoom && (st.focus < 0 || (b !== st.focus && bd < cur - 10))) { st.focus = b; st.focusSeen = now; }
    } else st.focus = -1;
    st.zoom = interp(st.zoom, st.focus >= 0 ? 1 : 0, dt, 2);
    if (st.camAuto) camera(c, dt); else { st.focusDist = 300; cam = null; }
    // the numbers the shaders get (ExhUpdatePointParams)
    const fu = shown(), fe = smooth(0, 1, st.full), k = clamp(Math.sqrt(d.n / Math.max(1, st.budget)), 1, 2.4) * (st.plain ? 1.5 : 1), x = objs[st.focus], L = st.light || d.centre;
    if (x) { const m = x.min.map((v, a) => (v + x.max[a]) / 2), h = x.min.map((v, a) => (x.max[a] - v) / 2 + 5), snap = st.full < 0.02 || !st.focusHalf; st.focusMid = snap ? m : interp3(st.focusMid, m, dt, 2.5); st.focusHalf = snap ? h : interp3(st.focusHalf, h, dt, 2.5); }
    if (st.focusHalf) { U.uFB.value.set(...st.focusMid, fe * (1 - st.review) * V.focusLight); U.uFH.value.set(...st.focusHalf); } else U.uFB.value.set(0, 0, 0, 0);
    U.uEA.value.set(st.review, now, st.preview ? 1 : 0, 0); U.uEB.value.set(V.dust * (1 + 0.8 * st.review), V.dustNear, V.gain, V.edge); U.uEL.value.set(L[0], L[1], L[2] + 30, V.lightRadius * 0.35); U.uEH.value.set(0, st.fade, V.stir, V.gamma);
    U.uEG.value.set(fu, V.fullSat, V.fullContrast, V.fullTone); U.uEX.value.set(V.dream, V.shineShare, V.shineGain, V.scatter); U.uEF.value.set(V.formShade, V.formEdges, 0, 0); U.uEP.value.set(V.dustCm * k, V.bareCm * k, V.grainCm * k, V.fullGlow); U.uBB.value.set(fu, V.bitsDrift, V.bitsSize, V.bitsGain); bits.visible = fu > 0.01;
    const life = V.touchSeconds * 1.45 + V.touchLinger * 4; st.waves.forEach((w, i) => { const a = now - w.t, on = w.amp > 0 && a >= 0 && a < life; U.uW.value[i].set(...w.at, on ? a : -1); U.uWA.value.setComponent(i, on ? w.amp : 0); });
    U.uLightAt.value.set(...L); U.uDL.value.set(...L, 170 * Math.max(0.05, st.fade)); U.uDH.value.set(...st.hand, st.sweep); U.uDT.value.set(now, 0.35, V.dustBright * (1 - 0.6 * fe), V.dustLit * st.fade * (1 - 0.95 * fe)); U.uDX.value.set(lerp(34, 16, st.zoom) * (1 - 0.45 * fe), st.fade * lerp(1, 0.45, st.zoom) * (1 - 0.6 * fe), 0, 1); halo.visible = st.fade > 0.01;
    U.uCam.value.set(...d.frame.toL(c.position.x, c.position.y, c.position.z));
    // a slow device: fewer (larger) points first, then fewer pixels
    perf.t += dt; perf.n++; if (perf.t > 2) { const fps = perf.n / perf.t; perf.t = perf.n = 0; st.fps = fps; if (perf.wait > 0) perf.wait--; else if (fps < 26 && !document.hidden) { perf.wait = 1; if (st.budget > 90000) { st.budget = Math.max(90000, Math.round(st.budget * 0.7)); points.geometry.setDrawRange(0, st.budget); } else if (scale > 0.55) scale *= 0.85; } }
    return true;
  }

  // ------------------------------------------------------------ writing on the picture (SPhoneTwinExhOverlay)
  const cv = document.createElement('canvas'); cv.className = 'exh-overlay'; stage.appendChild(cv); const g = cv.getContext('2d'), sv = new THREE.Vector3();
  const MONO = '"Droid Sans Mono", Consolas, Menlo, monospace', SANS = 'Roboto, "Segoe UI", "Malgun Gothic", "Apple SD Gothic Neo", sans-serif', F = { mono: `12px ${MONO}`, monoBig: `15px ${MONO}`, body: `15px ${SANS}`, small: `12px ${SANS}`, big: `300 61px ${SANS}`, title: `300 32px ${SANS}` };
  function overlay(c, data, status, ui) {
    const W = stage.clientWidth, H = stage.clientHeight, r = Math.min(devicePixelRatio || 1, 2); if (cv.width !== Math.round(W * r) || cv.height !== Math.round(H * r)) { cv.width = Math.round(W * r); cv.height = Math.round(H * r); }
    const small = W < 700, z = small ? 0.78 : 1, w = W / z, h = H / z, pad = small ? 16 : 40; g.setTransform(r * z, 0, 0, r * z, 0, 0); g.clearRect(0, 0, w, h); g.textBaseline = 'top'; if (!st.ready || o.gated()) return;
    const size = (s, f) => { g.font = f; return g.measureText(s).width; }, px = (f) => +/(\d+)px/.exec(f)[1];
    const text = (s, f, x, y, a, right) => { g.font = f; const m = g.measureText(s).width; if (right) x -= m; g.fillStyle = `rgba(0,0,0,${0.75 * a})`; for (const [i, j] of [[1, 1], [-1, 0], [0, -1]]) g.fillText(s, x + i, y + j); g.fillStyle = `rgba(255,255,255,${a})`; g.fillText(s, x, y); return m; };
    const box = (x, y, bw, bh, a, white) => { g.fillStyle = white ? `rgba(255,255,255,${a})` : `rgba(0,0,0,${a})`; g.fillRect(x, y, bw, bh); };
    const line = (pts, a, t) => { if (pts.length < 2) return; g.strokeStyle = `rgba(255,255,255,${a})`; g.lineWidth = t; g.beginPath(); pts.forEach((p, i) => (i ? g.lineTo(...p) : g.moveTo(...p))); g.stroke(); };
    const proj = (p) => { sv.set(...d.frame.toS(p)).applyMatrix4(c.matrixWorldInverse); if (sv.z > -0.05) return null; sv.applyMatrix4(c.projectionMatrix); return Math.abs(sv.x) < 1.6 && Math.abs(sv.y) < 1.6 ? [(sv.x + 1) / 2 * w, (1 - sv.y) / 2 * h] : null; };
    const fe = smooth(0, 1, st.full), focus = objs[st.focus];
    if (st.phase === 'visiting' && st.tracking) {
      const A = proj(st.light), list = objs.filter((x) => !x.shell && x.handD < V.lineRange).sort((a, b) => a.handD - b.handD).slice(0, small ? 5 : 8).sort((a, b) => (b === focus) - (a === focus)), put = [];
      if (A) for (const x of list) {
        const B = proj(x.near); if (!B) continue; const f = x === focus, a = (0.18 + 0.82 * clamp(1 - x.handD / V.lineRange, 0, 1) ** 1.3) * (1 - (f ? 0.3 : 0.65) * fe); line([A, B], a * (f ? 1 : 0.8), f ? 1.4 : 0.8); box(B[0] - 2, B[1] - 2, 4, 4, a, true);
        const l = Math.hypot(B[0] - A[0], B[1] - A[1]); if (l < 40) continue; let n = [-(B[1] - A[1]) / l, (B[0] - A[0]) / l]; if (n[1] > 0) n = n.map((v) => -v);
        const s = x.handD < 100 ? `${x.handD.toFixed(1)} cm` : `${(x.handD / 100).toFixed(2)} m`, ft = f ? F.monoBig : F.mono, tw = size(s, ft), th = px(ft), q = [A[0] + (B[0] - A[0]) * 0.6 + n[0] * (th / 2 + 4) - tw / 2, A[1] + (B[1] - A[1]) * 0.6 + n[1] * (th / 2 + 4) - th / 2], R = [q[0] - 3, q[1] - 2, q[0] + tw + 3, q[1] + th + 2];
        if (put.some((p) => p[0] < R[2] && R[0] < p[2] && p[1] < R[3] && R[1] < p[3])) continue; put.push(R); box(R[0], R[1], R[2] - R[0], R[3] - R[1], 0.5 * Math.min(1, a * 1.2)); text(s, ft, q[0], q[1], Math.min(1, a * 1.4)); if (f) text(x.name, F.small, B[0] + 8, B[1] - 6, 0.9);
      }
    }
    if (st.phase === 'review') { let seg = [], before = null; for (const p of st.path) { const q = before && Math.hypot(p[0] - before[0], p[1] - before[1]) > 300 ? null : proj([p[0], p[1], d.floor + 1]); if (q) seg.push(q); else { line(seg, 0.55, 1); seg = []; } before = p; } line(seg, 0.55, 1); }
    // time in the room
    const X = pad, Y = ui ? (small ? 128 : 58) : 30, s = `${Math.floor(seconds())}`, fo = st.phase === 'visiting' && focus ? `ZOOM  ·  ${focus.name}  ·  ${focus.handD.toFixed(1)} cm  ·  먼지 걷힘 ${Math.round(focus.share * 100)}%` : '';
    if (st.phase === 'visiting') box(X - 8, Y, Math.max(size('SECONDS', F.mono) + size('  ·  머문 시간 (초)', F.small), size(fo, F.body), size(s, F.big)) + 24, 72 + (fo ? 44 : 22), 0.5);
    text(s, F.big, X, Y + 6, st.phase === 'waiting' ? 0.35 : 1); const m = text('SECONDS', F.mono, X + 4, Y + 74, 0.6); text(st.phase === 'review' ? '  ·  머문 시간 (초) — 지난 체험' : '  ·  머문 시간 (초)', F.small, X + 4 + m, Y + 74, 0.6); if (fo) text(fo, F.body, X + 4, Y + 93, 0.9);
    // state
    const words = { waiting: ['WAITING FOR A VISITOR', '관객을 기다리는 중'], visiting: ['VISITING', '체험 중'], review: ['AFTER THE VISIT', '지난 체험 — 다음 관객이 오면 새로 시작'] }[st.phase], rows = [`EXHIBITION  ·  ${words[0]}`, words[1], ...status, ...(st.preview ? ['미리보기: 먼지를 모두 걷은 모습'] : [])], ry = ui ? (small ? 128 : 62) : 34;
    if (!small || st.phase !== 'visiting') rows.slice(0, small ? 2 : 9).forEach((t, i) => text(t, i ? F.small : F.mono, w - pad, ry + i * 18, i ? 0.8 : 0.9, true));
    // numbers that arrive
    if (st.info && data.length) { const lh = 17, y0 = h - 36 - lh * data.length, bw = Math.max(...data.map((t) => size(t, F.mono))) + 20; box(X - 10, y0 - 8, bw, lh * data.length + 14, 0.55); box(X - 10, y0 - 8, 1, lh * data.length + 14, 0.7, true); data.forEach((t, i) => text(t, F.mono, X, y0 + lh * i, i ? 0.75 : 0.95)); }
    if (st.phase === 'review' && st.path.length) {
      const all = objs.filter((x) => !x.shell), hit = all.filter(touched).sort((a, b) => b.share - a.share || b.nearSec - a.nearSec), title = `${Math.floor(seconds())}초 머묾   ·   만진 사물 ${hit.length} / ${all.length}`;
      const list = hit.slice(0, small ? 7 : 12).map((x) => (small ? `${x.name} — 닿음 ${x.contactSec.toFixed(1)}초 · 걷힘 ${Math.round(x.share * 100)}%` : `${x.name}   —   다가감 ${x.nearSec.toFixed(1)}초  ·  닿음 ${x.contactSec.toFixed(1)}초  ·  먼지 걷힘 ${Math.round(x.share * 100)}%`)); if (!hit.length) list.push('만진 사물이 없습니다'); list.push('', small ? '먼지가 걷힌 자리만 제 색으로 남습니다' : '먼지가 걷힌 자리만 제 색으로 남아 있습니다 · 다음 관객이 들어오면 새로 시작');
      const ft = small ? `300 23px ${SANS}` : F.title, lh = 22, y0 = Math.max(small ? 250 : 170, h * 0.3); box(X - 16, y0 - 14, Math.max(size(title, ft), ...list.map((t) => size(t, F.body))) + 32, 66 + lh * list.length, 0.6); text(title, ft, X, y0, 1); list.forEach((t, i) => text(t, F.body, X, y0 + 44 + lh * i, 0.85));
    }
    if (!small && ui) text(o.hint(), F.small, w - pad, h - 30, 0.38, true);
  }

  return { st, V, U, load, update, render, overlay, point, demoStep, ownStep, startVisit, endVisit, wake, mute, wave, demoReset() { demo = null; },
    get own() { return own; }, set own(v) { own = v; }, get objs() { return objs; }, get vol() { return vol; }, get data() { return d; }, get cam() { return cam; }, get audio() { return ac; },
    toL: (v) => d.frame.toL(v.x, v.y, v.z), toS: (p) => d.frame.toS(p), dirL: (v) => { const q = d.frame.dirL(v.x, v.y, v.z), l = Math.hypot(q[0], q[1]) || 1; return [q[0] / l, q[1] / l]; }, seconds, touched, front,
    setOn(on) { st.on = on; root.visible = on; cv.style.display = on ? '' : 'none'; if (on && !st.light) cam = null; mute(); }, resize };
}
