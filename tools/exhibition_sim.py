"""A visitor for the exhibition mode, without devices: walks up to objects of a scan's collision file, holds the hand at
each one and wipes slowly (the dust comes off, the camera moves in), moves on, and at the end leaves (review).

  py tools/exhibition_sim.py --scan phone_scan_20261030_1311                      # phone (PTP1 -> 127.0.0.1:7777)
  py tools/exhibition_sim.py --scan ... --mode uwb --uwb-port 8000               # UWB tag (OSC /tag/position cm, room frame)
  py tools/exhibition_sim.py --scan ... --mode both --uwb-stop 20                 # UWB stops after 20 s, the phone carries on
  options: --objects 침대,화장대 (names, default: a few that are not walls) --linger 5 --end 6 (seconds of leaving at the end)
Reads ARKO_PROJECT/PhoneTwinScans/<scan>.json and collisions/<scan>.json. Prints where the hand is and Unreal's PTH1 replies."""
import argparse, json, math, os, socket, struct, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
SCANS = os.path.normpath(os.path.join(HERE, '..', '..', 'ARKO_PROJECT', 'PhoneTwinScans'))


def osc(address, *args):
    def pad(b): return b + b'\0' * (4 - len(b) % 4)
    tags = ',' + ''.join('f' for _ in args)
    return pad(address.encode()) + pad(tags.encode()) + b''.join(struct.pack('>f', float(a)) for a in args)


def load(scan):
    meta = json.load(open(os.path.join(SCANS, scan + '.json'), encoding='utf-8'))
    col = json.load(open(os.path.join(SCANS, 'collisions', scan + '.json'), encoding='utf-8'))
    shapes = []
    for c in col['collisions']:
        v = c.get('voxel') or col.get('voxel', 0.04)
        f = c['cells']
        cells = [((f[i] + .5) * v, (f[i + 1] + .5) * v, (f[i + 2] + .5) * v) for i in range(0, len(f) - 2, 3)]
        shapes.append(dict(name=c.get('name') or c.get('label', '?'), cells=cells, voxel=v))
    return meta, shapes


def lerp(a, b, t):
    return tuple(a[k] + (b[k] - a[k]) * t for k in range(3))


def main():
    for s in (sys.stdout, sys.stderr):
        try: s.reconfigure(encoding='utf-8', errors='replace')
        except (AttributeError, ValueError): pass
    ap = argparse.ArgumentParser()
    ap.add_argument('--scan', default='phone_scan_20261030_1311')
    ap.add_argument('--target', default='127.0.0.1')
    ap.add_argument('--mode', choices=['phone', 'uwb', 'both'], default='phone')
    ap.add_argument('--uwb-port', type=int, default=8000)
    ap.add_argument('--uwb-stop', type=float, default=0, help='both: the UWB tag goes silent after this many seconds')
    ap.add_argument('--objects', default='')
    ap.add_argument('--linger', type=float, default=5.0)
    ap.add_argument('--end', type=float, default=6.0)
    ap.add_argument('--hz', type=float, default=30)
    a = ap.parse_args()
    meta, shapes = load(a.scan)
    mn, mx = meta['bounds']['min'], meta['bounds']['max']
    floor = meta['a'][1] if meta.get('a') else mn[1]
    centre = ((mn[0] + mx[0]) / 2, floor + 1.15, (mn[2] + mx[2]) / 2)
    want = [n for n in a.objects.split(',') if n] if a.objects else None
    pick = [s for s in shapes if (s['name'] in want if want else not s['name'].startswith('벽') and s['name'] != '문' and len(s['cells']) > 300)]
    if not want:
        pick = pick[:5]
    # per object: the cell facing the room's middle at a hand's height, and a hand spot 9 cm in front of it
    stops = []
    for s in pick:
        ys = sorted(c[1] for c in s['cells'])
        lo, hi = ys[int(len(ys) * .3)], ys[-1]
        best, bd = None, 1e9
        for c in s['cells']:
            if c[1] < lo: continue
            d = math.hypot(c[0] - centre[0], c[2] - centre[2]) + abs(c[1] - (floor + 1.0)) * .5
            if d < bd: bd, best = d, c
        dx, dz = centre[0] - best[0], centre[2] - best[2]
        L = math.hypot(dx, dz) or 1
        out = (dx / L, 0, dz / L)
        hand = (best[0] + out[0] * .09, best[1] + .03, best[2] + out[2] * .09)
        near = (best[0] + out[0] * .7, floor + 1.15, best[2] + out[2] * .7)
        stops.append(dict(name=s['name'], cell=best, hand=hand, near=near, out=out))
    # the route as (time, position) keys: walk at 0.8 m/s, reach in 1.5 s, wipe for --linger s, back off
    keys, t, p = [], 0.0, centre
    keys.append((t, p))
    for st in stops:
        d = math.dist(p, st['near']); t += max(1.0, d / .8); keys.append((t, st['near']))
        t += 1.5; keys.append((t, st['hand']))
        st['t0'] = t; t += a.linger; st['t1'] = t; keys.append((t, st['hand']))
        t += 1.2; keys.append((t, st['near'])); p = st['near']
    walk_end = t
    total = walk_end + a.end
    print(f'{a.scan}: {len(stops)} objects ({", ".join(s["name"] for s in stops)}), walk {walk_end:.0f} s + leaving {a.end:.0f} s, mode {a.mode}', flush=True)

    def pos(tt):
        for (ta, pa), (tb, pb) in zip(keys, keys[1:]):
            if tt <= tb:
                u = 0 if tb == ta else (tt - ta) / (tb - ta)
                u = u * u * (3 - 2 * u)
                q = lerp(pa, pb, u)
                for st in stops:   # wiping: small circles along the surface while lingering
                    if st['t0'] <= tt <= st['t1']:
                        w = (tt - st['t0']) * 1.6
                        side = (-st['out'][2], 0, st['out'][0])
                        q = (q[0] + side[0] * .1 * math.sin(w), q[1] + .07 * math.cos(w * .8), q[2] + side[2] * .1 * math.sin(w))
                return q
        return keys[-1][1]

    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try: rx.bind(('0.0.0.0', 4211)); rx.setblocking(False)
    except OSError: rx = None
    seq, t0, last = 0, time.time(), 0
    reply = ''
    while True:
        tt = time.time() - t0
        if tt > total: break
        q = pos(min(tt, walk_end))
        prev = pos(max(0, min(tt, walk_end) - .1))
        f = [q[k] - prev[k] for k in range(3)]; n = math.sqrt(sum(c * c for c in f)) or 1
        f = [c / n for c in f] if n > 1e-4 else [1, 0, 0]
        walking = tt <= walk_end
        seq += 1
        if a.mode in ('phone', 'both'):
            v = 1 if walking else 0   # leaving = the walking test stops
            line = f'PTP1,{seq},{v},{q[0]:.4f},{q[1]:.4f},{q[2]:.4f},{f[0]:.4f},{f[1]:.4f},{f[2]:.4f},0,1,0,{a.scan},{v}\n'
            tx.sendto(line.encode(), (a.target, 7777))
        if a.mode in ('uwb', 'both') and walking and not (a.uwb_stop and tt > a.uwb_stop):
            # room frame R (no A·B in the scan: R = S with Y up -> Z up, +Y = -S.z), centimetres as the gateway sends
            tx.sendto(osc('/tag/position', q[0] * 100, -q[2] * 100, q[1] * 100), (a.target, a.uwb_port))
        if rx:
            try:
                while True:
                    d, _ = rx.recvfrom(256); s = d.decode('ascii', 'replace').split(',')
                    if s[0] == 'PTH1' and len(s) >= 7: reply = f'vib {int(s[3]):3d} obj {s[5]} {int(s[6]) / 10:.1f} cm'
            except (BlockingIOError, ConnectionResetError): pass
        if tt - last > 1.0:
            last = tt
            at = next((st['name'] for st in stops if st['t0'] - 1.5 <= tt <= st['t1'] + .5), '')
            print(f'{tt:5.1f}s  hand ({q[0]:+.2f}, {q[1]:+.2f}, {q[2]:+.2f})  {"at " + at if at else ("walking" if walking else "left")}  {reply}', flush=True)
        time.sleep(1 / a.hz)
    print('done', flush=True)


if __name__ == '__main__':
    main()
