"""TouchDesigner stand-in: runs the real touchdesigner/td_core.py (the phonetwin_core DAT) outside TouchDesigner, with real
OSC in and out, so the TouchDesigner route can be tested without the TD app:

  UWB gateway (or tools/apeficiation_sim.py) -> :8000 uwb_in -> handle_uwb() -> /tag/* passed on -> Unreal :7001
  Unreal -> :7000 osc_in -> handle() -> tick() 30 Hz -> /td/* -> Unreal :7001

  py tools/td_standin.py --seconds 60 [--uwb-port 8000 --in-port 7000 --out 127.0.0.1:7001 --report report.json]
Stop TouchDesigner first (same ports). Prints a summary; --report writes it as JSON."""
import argparse, collections, json, os, socket, struct, sys, time, traceback, types

HERE = os.path.dirname(os.path.abspath(__file__))


def _pad(b):
    return b + b'\0' * (4 - len(b) % 4)


def encode(address, args):
    tags, data = ',', b''
    for a in args:
        if isinstance(a, bool) or isinstance(a, int):
            tags += 'i'; data += struct.pack('>i', int(a))
        elif isinstance(a, float):
            tags += 'f'; data += struct.pack('>f', a)
        else:
            tags += 's'; data += _pad(str(a).encode('utf-8'))
    return _pad(address.encode('utf-8')) + _pad(tags.encode('ascii')) + data


def _str(b, i):
    j = b.index(b'\0', i)
    return b[i:j].decode('utf-8', 'replace'), (j + 4) & ~3


def decode(b):
    if b.startswith(b'#bundle'):
        out, i = [], 16
        while i < len(b):
            n = struct.unpack('>i', b[i:i + 4])[0]
            out += decode(b[i + 4:i + 4 + n]); i += 4 + n
        return out
    addr, i = _str(b, 0)
    tags, i = _str(b, i)
    args = []
    for t in tags[1:]:
        if t == 'i': args.append(struct.unpack('>i', b[i:i + 4])[0]); i += 4
        elif t == 'f': args.append(struct.unpack('>f', b[i:i + 4])[0]); i += 4
        elif t == 'd': args.append(struct.unpack('>d', b[i:i + 8])[0]); i += 8
        elif t == 's': s, i = _str(b, i); args.append(s)
        elif t in 'TF': args.append(1 if t == 'T' else 0)
        else: raise ValueError('tag ' + t)
    return [(addr, args)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--core', default=os.path.join(HERE, '..', 'touchdesigner', 'td_core.py'))
    ap.add_argument('--seconds', type=float, default=60)
    ap.add_argument('--in-port', type=int, default=7000)
    ap.add_argument('--uwb-port', type=int, default=8000)
    ap.add_argument('--out', default='127.0.0.1:7001')
    ap.add_argument('--smooth', type=float, default=0.0)
    ap.add_argument('--report', default='')
    a = ap.parse_args()
    host, port = a.out.split(':')
    out_addr = (host, int(port))

    class Par:
        def __init__(self, v): self.v = v
        def eval(self): return self.v
    pars = dict(Smoothing=0.15, Simulate=False, Proxrange=200, Outrate=30, Outactive=True, Inport=a.in_port, Outhost=host,
                Outport=int(port), Trailfade=6.0, Trailwidth=14.0, Trailglow=1.0, Uwbin=True, Uwbport=a.uwb_port, Uwbforward=True, Uwbsmooth=a.smooth)
    comp = types.SimpleNamespace(par=types.SimpleNamespace(**{k: Par(v) for k, v in pars.items()}))
    clock = types.SimpleNamespace(seconds=time.monotonic())
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sent = collections.Counter()

    class Out:
        def sendOSC(self, address, args):
            tx.sendto(encode(address, list(args)), out_addr)
            sent['/td/object/*' if address.startswith('/td/object/') else address] += 1

    class Text:
        text = ''
    monitor = Text()
    def op(name):
        return Out() if name == 'osc_out' else monitor if name == 'monitor' else None
    g = {'me': types.SimpleNamespace(parent=lambda: comp), 'absTime': clock, 'op': op, '__name__': 'phonetwin_core'}
    exec(compile(open(a.core, encoding='utf-8').read(), a.core, 'exec'), g)

    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); rx.bind(('0.0.0.0', a.in_port)); rx.setblocking(False)
    ux = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); ux.bind(('0.0.0.0', a.uwb_port)); ux.setblocking(False)
    got = collections.Counter(); errors = []
    t0 = time.monotonic(); last_tick = 0.0; last_print = t0
    print(f'TD stand-in: Unreal in :{a.in_port}, UWB in :{a.uwb_port}, out -> {a.out}, {a.seconds:.0f} s', flush=True)
    while time.monotonic() - t0 < a.seconds:
        clock.seconds = time.monotonic()
        busy = False
        for sock, kind in ((rx, 'unreal'), (ux, 'uwb')):
            try:
                data, peer = sock.recvfrom(65535)
            except (BlockingIOError, ConnectionResetError):
                continue
            busy = True
            try:
                for addr, args in decode(data):
                    got[kind + ' ' + addr] += 1
                    if kind == 'uwb':
                        g['handle_uwb'](addr, args, types.SimpleNamespace(address=peer[0], port=peer[1]))
                    else:
                        g['handle'](addr, args)
            except Exception:
                errors.append(traceback.format_exc())
        if clock.seconds - last_tick >= 1 / 30:
            last_tick = clock.seconds
            try:
                g['tick']()
            except Exception:
                errors.append(traceback.format_exc())
        if clock.seconds - last_print > 5:
            last_print = clock.seconds
            print(time.strftime('%H:%M:%S'), 'in', sum(v for k, v in got.items() if k.startswith('unreal')), 'uwb', sum(v for k, v in got.items() if k.startswith('uwb')),
                  'out', sum(sent.values()), '| monitor:', monitor.text.splitlines()[4:6] if monitor.text else '', flush=True)
        if not busy:
            time.sleep(0.001)
    S = g['S']
    rep = dict(received=dict(got), sent=dict(sent), errors=errors[:3], uwb_in={k: v for k, v in S['uwb_in'].items() if k != 'smooth'},
               exhibition=S['exh'], input=g['source_name'](), live=S['live'], monitor=monitor.text.splitlines())
    print(json.dumps(rep, ensure_ascii=False, indent=1, default=str))
    if a.report:
        open(a.report, 'w', encoding='utf-8').write(json.dumps(rep, ensure_ascii=False, indent=1, default=str))


if __name__ == '__main__':
    main()
