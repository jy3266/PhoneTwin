// The exhibition (Unreal's 전시 모드) for the web page: Unreal works out the finished points of every scan (the scan laid on the
// shapes the names predict, holes filled, a shade / edge class per point) and this packs them into web_scans/<id>.exh.
//   node tools/bake_exhibition.mjs              all scans (needs Unreal; close the editor first)
//   node tools/bake_exhibition.mjs --raw <dir>  only pack .exhraw files that are there already
// Run it again after editing collisions, so the web shows the new shapes (the format is in PROTOCOL.md §7).
import fs from 'fs';
import os from 'os';
import path from 'path';
import zlib from 'zlib';
import { spawnSync } from 'child_process';
import { fileURLToPath } from 'url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const arg = (n) => { const i = process.argv.indexOf(n); return i > 0 ? process.argv[i + 1] : null; };
const PROJECT = arg('--project') || path.join(ROOT, '..', 'ARKO_PROJECT', 'ARKO_PROJECT.uproject');
const ENGINE = arg('--engine') || 'D:/Unreal Projects/UE_5.5';
const BITS = 14;

let raw = arg('--raw');
if (!raw) {
  raw = fs.mkdtempSync(path.join(os.tmpdir(), 'pt-bake-'));
  console.log('Unreal works out the points of every scan (about a minute)…');
  const r = spawnSync(path.join(ENGINE, 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'), [PROJECT, '/Engine/Maps/Entry', '-game', '-nullrhi', '-unattended', '-nosplash', '-nosound',
    '-PhoneTwinExhibition', '-NoPhoneTwinRelay', '-NoPhoneTwinSetup', `-PhoneTwinWebBake=${raw.replace(/\\/g, '/')}`], { stdio: 'ignore', timeout: 600000 });
  if (r.error) throw r.error;
}

const spread = (v) => { v &= 0x3ff; v = (v | (v << 16)) & 0x30000ff; v = (v | (v << 8)) & 0x300f00f; v = (v | (v << 4)) & 0x30c30c3; return (v | (v << 2)) & 0x9249249; };
function pack(file) {
  const b = fs.readFileSync(file);
  if (b.toString('latin1', 0, 4) !== 'PTX1') throw new Error(`${file}: not a bake`);
  const len = b.readUInt32LE(4), head = JSON.parse(b.toString('utf8', 8, 8 + len)), n = head.points;
  const p0 = 8 + len, c0 = p0 + n * 6, k0 = c0 + n * 3;
  if (b.length !== k0 + n) throw new Error(`${file}: ${b.length} bytes, expected ${k0 + n}`);
  const q = new Uint16Array(n * 3);
  for (let i = 0; i < n * 3; i++) q[i] = b.readUInt16LE(p0 + i * 2) >> (16 - BITS);
  // neighbours next to each other inside every group: the differences are small and pack well
  const order = new Uint32Array(n);
  let at = 0;
  for (const count of [head.room, ...head.objects.map((o) => o.points)]) {
    const key = new Float64Array(count);
    for (let i = 0; i < count; i++) { const j = (at + i) * 3, s = BITS - 10; key[i] = (spread(q[j] >> s) | (spread(q[j + 1] >> s) << 1) | (spread(q[j + 2] >> s) << 2)) >>> 0; }
    const idx = Array.from({ length: count }, (_, i) => i).sort((x, y) => key[x] - key[y]);
    for (let i = 0; i < count; i++) order[at + i] = at + idx[i];
    at += count;
  }
  if (at !== n) throw new Error(`${file}: groups hold ${at} of ${n} points`);
  const planes = Buffer.alloc(n * 10), prev = new Int32Array(6);
  for (let i = 0; i < n; i++) {
    const s = order[i];
    for (let a = 0; a < 3; a++) {
      const v = q[s * 3 + a], d = v - prev[a], z = (d << 1) ^ (d >> 31); prev[a] = v;
      planes[a * 2 * n + i] = z & 255; planes[(a * 2 + 1) * n + i] = z >> 8;
      const c = b[c0 + s * 3 + a]; planes[(6 + a) * n + i] = (c - prev[3 + a]) & 255; prev[3 + a] = c;
    }
    planes[9 * n + i] = b[k0 + s];
  }
  head.bits = BITS;
  const j = Buffer.from(JSON.stringify(head), 'utf8'), h = Buffer.alloc(8); h.write('PTX2', 0, 'latin1'); h.writeUInt32LE(j.length, 4);
  const out = path.join(ROOT, 'web_scans', `${head.scan}.exh`), gz = zlib.gzipSync(Buffer.concat([h, j, planes]), { level: 9 });
  fs.writeFileSync(out, gz);
  console.log(`${head.scan}: ${n.toLocaleString()} points, ${head.objects.length} objects, ${(gz.length / 1e6).toFixed(2)} MB`);
}
const files = fs.readdirSync(raw).filter((f) => f.endsWith('.exhraw'));
if (!files.length) { console.error('no .exhraw files — is the Unreal editor open, or the project not built?'); process.exit(1); }
for (const f of files) pack(path.join(raw, f));
