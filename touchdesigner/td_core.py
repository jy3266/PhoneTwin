# Phone Twin — OSC in (Unreal PhoneTwinLink) -> audience / object tables -> motion signals -> OSC out
# This text lives in the 'phonetwin_core' DAT of Phone_Twin_Project.toe (built by build_phonetwin_td.py).
#
# In (PROTOCOL.md §4, Unreal sends at 30 Hz; room frame R: metres, origin = floor mark A, +X towards B, +Y left, +Z up)
#   /phonetwin/state    active walk source(0 phone, 1 ESP32) objectCount
#   /phonetwin/scan     scanId
#   /phonetwin/pos      x y z                                    (audience = tracked device)
#   /phonetwin/dir      fx fy fz yawDeg
#   /phonetwin/nearest  objectId distCm intensity01 contact name  (what the vibration uses; -1 cm = out of range)
#   /phonetwin/object   index id name label floorCm handCm cx cy cz radiusCm   (one per object, every frame)
#   /phonetwin/touch    index id name strength                  (once, when the audience touches an object; -1 = scan surface)
#   /phonetwin/input    source name signalAgeS                  (0 휴대폰 / 1 UWB 태그 or ESP32; seconds since its last packet, -1 = none)
#   /phonetwin/uwb      residualM anchors fresh                 (UWB gateway quality; the Apeficiation gateway sends none: -1 0 0)
#   /phonetwin/look     mode on name                            (1 s: Unreal light look 0 예전 빛 1 기억 2 물결 3 별빛, K on/off)
#   /phonetwin/marks    ax ay bx by source                      (1 s: floor marks A·B, room frame m; source 0 none 1 scan 2 phone)
#   /phonetwin/shape    index x0 y0 x1 y1 real                  (1 s: an object's floor footprint, room frame m; real 1 = collision shape)
#   /phonetwin/exhibition phase seconds focusIndex focusName uncovered   (exhibition mode: 0 waiting 1 visiting 2 review)
# UWB in (uwb_in DAT on Uwbport, when Uwbin is on = the "TouchDesigner route"; Unreal then does not listen on that port)
#   /tag/position x y z (cm, the gateway's frame) · /tag/heading yaw · /tag/quality residual anchors valid
#   -> shown in the monitor / signals, and passed on unchanged (Uwbsmooth > 0: smoothed) to Unreal at Outhost:Outport
# Out (to Outhost:Outport, at Outrate Hz)
#   /td/state      active live sim objectCount
#   /td/audience   x y z speed headingDeg
#   /td/velocity   vx vy vz accel
#   /td/energy     0..1 (walking speed, 1 = 1.2 m/s)
#   /td/nearest    index id proximity floorCm name
#   /td/object/<i> proximity floorCm approachCmPerS id name
#   /td/proximity  proximity of every object, in index order
#   /td/touch      index id name strength                       (passed on when it happens)
#   /td/input      source name                                  (who drives the audience: 휴대폰 / UWB 태그 / ESP32)
#   /td/look       mode on name                                 (Unreal's light look, so lights can follow it)
#   /td/marks      ax ay bx by source                           (floor marks A·B)
#   /td/uwb        x y z rateHz ageS fresh                      (the UWB tag as TouchDesigner received it, cm; shown by Unreal's exhibition overlay)
#   /td/uwbpeer    ip                                           (1 s: the gateway's address, so Unreal can send the vibration back to it)
#   /tag/position · /tag/heading · /tag/quality                 (passed on as they arrive, TouchDesigner route)
# Light trail: the 'light_trail' Script TOP keeps a glowing trace of where the audience walked (fades over Trailfade s).
import math

S = None
SIM_OBJECTS = [   # id, name, label, cx, cy, cz (m, R frame), radius (m)
	(1, '의자', 'chair', 1.2, 0.9, 0.45, 0.35),
	(2, '화분', 'potted plant', 2.7, -0.8, 0.4, 0.3),
	(3, '책상', 'desk', 0.4, -1.3, 0.7, 0.5),
	(101, '노트북', 'laptop', 3.3, 1.1, 0.8, 0.2),
]


def comp():
	return me.parent()


def reset():
	global S
	S = dict(last=-1e9, live=False, sim=False, msgs=0, active=0, walk=0, source=0, count=0, scan='',
	         pos=[0.0, 0.0, 0.0], dir=[1.0, 0.0, 0.0], yaw=0.0,
	         near_id=-1, near_cm=-1.0, near_int=0.0, near_contact=0, near_name='',
	         objects={}, vel=[0.0, 0.0, 0.0], speed=0.0, accel=0.0, prev=None, prevAt=0.0,
	         trail=[], sendAcc=0.0, lastTick=None, view=None, glow=None, lastPx=None, flashes=[], touches=[], simNear={},
	         input_name='', input_age=-1.0, uwb=[-1.0, 0, 0], look=[2, 1, ''], marks=[0.0, 0.0, 0.0, 0.0, 0], shapes={},
	         exh=[-1, 0.0, -1, '', 0.0], peerAt=0.0,
	         uwb_in=(S or {}).get('uwb_in') or dict(pos=[0.0, 0.0, 0.0], heading=None, quality=None, at=-1e9, count=0, rate=0.0, rateAt=0.0, rateN=0, peer='', fwd=0, smooth=None))


def source_name():
	"""What drives the audience, as Unreal names it (older Unreal: by the source number)."""
	return S['input_name'] or ('휴대폰' if S['source'] == 0 else 'UWB 태그')


reset()


def _alpha(dt):
	tau = max(1e-3, float(comp().par.Smoothing.eval()))
	return 1.0 - math.exp(-dt / tau)


def handle(address, args, fromSim=False):
	"""One OSC message (from the OSC In DAT callback or the simulator)."""
	if S is None:
		reset()
	now = absTime.seconds
	if not fromSim:
		if S['sim']:   # real data arrived: drop everything the simulator made up
			reset()
		S['last'] = now
		S['msgs'] += 1
	a = list(args)
	try:
		if address == '/phonetwin/state':
			S['active'], S['walk'], S['source'], S['count'] = int(a[0]), int(a[1]), int(a[2]), int(a[3])
			for k in [k for k in S['objects'] if k >= S['count']]:
				del S['objects'][k]
			for k in [k for k in S['shapes'] if k >= S['count']]:
				del S['shapes'][k]
		elif address == '/phonetwin/input':
			S['source'], S['input_name'] = int(a[0]), str(a[1])
			S['input_age'] = float(a[2]) if len(a) > 2 else -1.0
		elif address == '/phonetwin/uwb':
			S['uwb'] = [float(a[0]), int(a[1]), int(a[2])]
		elif address == '/phonetwin/look':
			S['look'] = [int(a[0]), int(a[1]), str(a[2]) if len(a) > 2 else '']
		elif address == '/phonetwin/marks':
			S['marks'] = [float(a[0]), float(a[1]), float(a[2]), float(a[3]), int(a[4])]
		elif address == '/phonetwin/shape':
			S['shapes'][int(a[0])] = [float(a[1]), float(a[2]), float(a[3]), float(a[4]), int(a[5]) if len(a) > 5 else 1]
		elif address == '/phonetwin/pos':
			S['pos'] = [float(a[0]), float(a[1]), float(a[2])]
			_on_pos(now)
		elif address == '/phonetwin/dir':
			S['dir'] = [float(a[0]), float(a[1]), float(a[2])]
			if len(a) > 3:
				S['yaw'] = float(a[3])
		elif address == '/phonetwin/nearest':
			S['near_id'], S['near_cm'], S['near_int'], S['near_contact'] = int(a[0]), float(a[1]), float(a[2]), int(a[3])
			S['near_name'] = str(a[4]) if len(a) > 4 else ''
		elif address == '/phonetwin/object':
			i = int(a[0])
			o = S['objects'].get(i) or dict(approach=0.0, at=None, prevCm=None)
			cm = float(a[4])
			if o['at'] is not None and o['prevCm'] is not None:
				dt = now - o['at']
				if 1e-3 < dt < 0.5:
					o['approach'] += _alpha(dt) * (-(cm - o['prevCm']) / dt - o['approach'])
			o.update(id=int(a[1]), name=str(a[2]), label=str(a[3]), cm=cm, hand=float(a[5]),
			         c=[float(a[6]), float(a[7]), float(a[8])], r=float(a[9]), at=now, prevCm=cm)
			S['objects'][i] = o
		elif address == '/phonetwin/scan':
			S['scan'] = str(a[0]) if a else ''
		elif address == '/phonetwin/touch':
			strength = float(a[3]) if len(a) > 3 else 1.0
			S['flashes'].append(dict(x=S['pos'][0], y=S['pos'][1], at=now, s=strength))
			S['touches'].append([int(a[0]), int(a[1]), str(a[2]) if len(a) > 2 else '', strength])
		elif address == '/phonetwin/exhibition':
			S['exh'] = [int(a[0]), float(a[1]), int(a[2]), str(a[3]) if len(a) > 3 else '', float(a[4]) if len(a) > 4 else 0.0]
	except (IndexError, ValueError, TypeError):
		pass


def handle_uwb(address, args, peer=None):
	"""The UWB gateway's OSC, received by TouchDesigner itself (uwb_in DAT, port Uwbport): kept for the monitor and the
	signals, and passed straight on to Unreal (osc_out = Outhost:Outport, Unreal's TdInPort) — the TouchDesigner route.
	Addresses and units stay the gateway's (/tag/position in cm), so Unreal treats them exactly like the direct route."""
	if S is None:
		reset()
	u = S['uwb_in']
	now = absTime.seconds
	a = list(args)
	if peer is not None:
		try:
			u['peer'] = str(peer.address)
		except Exception:
			pass
	try:
		if address == '/tag/position' and len(a) >= 3:
			p = [float(a[0]), float(a[1]), float(a[2])]
			sm = _par('Uwbsmooth', 0.0)
			if sm > 0 and u['smooth'] is not None and now - u['at'] < 0.5:
				al = 1.0 - math.exp(-(now - u['at']) / sm)
				p = [u['smooth'][k] + al * (p[k] - u['smooth'][k]) for k in range(3)]
			u['smooth'] = p
			u['pos'], u['at'] = p, now
			u['count'] += 1
			u['rateN'] += 1
			if now - u['rateAt'] >= 1.0:
				u['rate'] = u['rateN'] / max(1e-3, now - u['rateAt'])
				u['rateN'], u['rateAt'] = 0, now
			a = p + a[3:]
		elif address == '/tag/heading' and a:
			u['heading'] = float(a[0])
		elif address == '/tag/quality' and a:
			u['quality'] = [float(x) for x in a[:3]]
		else:
			return
	except (ValueError, TypeError):
		return
	if _par('Uwbforward', 1.0) > 0:
		out = op('osc_out')
		if out is not None:
			out.sendOSC(address, a)
			u['fwd'] += 1


def uwb_live():
	return S is not None and absTime.seconds - S['uwb_in']['at'] < 1.0


def _on_pos(now):
	p, prev = S['pos'], S['prev']
	if prev is not None:
		dt = now - S['prevAt']
		if dt > 0.5:   # a gap: do not turn it into a jump in speed
			S['vel'], S['speed'], S['accel'] = [0.0, 0.0, 0.0], 0.0, 0.0
		elif dt > 1e-3:
			al = _alpha(dt)
			v = [(p[k] - prev[k]) / dt for k in range(3)]
			S['vel'] = [S['vel'][k] + al * (v[k] - S['vel'][k]) for k in range(3)]
			sp = math.hypot(S['vel'][0], S['vel'][1])
			S['accel'] += al * ((sp - S['speed']) / dt - S['accel'])
			S['speed'] = sp
	S['prev'], S['prevAt'] = list(p), now
	tr = S['trail']
	if not tr or math.hypot(p[0] - tr[-1][0], p[1] - tr[-1][1]) > 0.02:
		tr.append((p[0], p[1]))
		del tr[:-400]


def simulate(now):
	"""Walks a figure eight between made-up objects, so the network can be tried without Unreal."""
	t = now * 0.3
	x, y = 1.8 + 1.6 * math.sin(t), 1.0 * math.sin(2 * t)
	dx, dy = 1.6 * math.cos(t), 2.0 * math.cos(2 * t)
	yaw = math.degrees(math.atan2(dy, dx))
	handle('/phonetwin/state', [1, 1, 0, len(SIM_OBJECTS)], True)
	handle('/phonetwin/scan', ['simulation'], True)
	handle('/phonetwin/input', [0, '휴대폰 (시뮬레이션)', 0.03], True)
	handle('/phonetwin/look', [2, 1, '물결'], True)
	handle('/phonetwin/marks', [0.0, 0.0, 1.0, 0.0, 1], True)
	for i, (oid, name, label, cx, cy, cz, r) in enumerate(SIM_OBJECTS):
		handle('/phonetwin/shape', [i, cx - r, cy - r * 0.7, cx + r, cy + r * 0.7, 1], True)
	handle('/phonetwin/pos', [x, y, 1.2], True)
	handle('/phonetwin/dir', [math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0.0, yaw], True)
	best = (1e9, -1, '')
	for i, (oid, name, label, cx, cy, cz, r) in enumerate(SIM_OBJECTS):
		floor = max(0.0, math.hypot(x - cx, y - cy) - r) * 100
		hand = max(0.0, math.sqrt((x - cx) ** 2 + (y - cy) ** 2 + (1.2 - cz) ** 2) - r) * 100
		handle('/phonetwin/object', [i, oid, name, label, floor, hand, cx, cy, cz, r * 100], True)
		if hand < best[0]:
			best = (hand, oid, name)
		near = floor < 35
		if near and not S['simNear'].get(i):
			handle('/phonetwin/touch', [i, oid, name, 1.0], True)
		S['simNear'][i] = near
	d = best[0]
	inten = 0.0 if d >= 30 else min(1.0, (30 - d) / 27)
	handle('/phonetwin/nearest', [best[1] if d < 30 else -1, d if d < 30 else -1, inten, 1 if d <= 3 else 0, best[2] if d < 30 else ''], True)


def _clamp01(v):
	return 0.0 if v < 0 else 1.0 if v > 1 else v


def tick():
	"""Every frame (frame_exec): simulator, proximity, tables, signals CHOP, map, OSC out."""
	if S is None:
		reset()
	c = comp()
	now = absTime.seconds
	dt = 0.0 if S['lastTick'] is None else max(0.0, min(0.25, now - S['lastTick']))
	S['lastTick'] = now
	S['live'] = now - S['last'] < 1.0
	if not S['live']:
		if c.par.Simulate.eval():
			S['sim'] = True
			simulate(now)
		elif S['sim'] or S['active']:
			last, msgs = S['last'], S['msgs']
			reset()
			S['last'], S['msgs'] = last, msgs

	rng = max(1.0, float(c.par.Proxrange.eval()))
	for o in S['objects'].values():
		o['prox'] = _clamp01(1.0 - o['cm'] / rng) if S['active'] else 0.0

	_tables()
	_monitor()
	_trail(dt, now)
	for name in ('signals', 'map', 'light_trail'):
		o = op(name)
		if o is not None:
			o.cook(force=True)

	S['sendAcc'] += dt
	rate = max(1.0, float(c.par.Outrate.eval()))
	if S['sendAcc'] >= 1.0 / rate:
		S['sendAcc'] %= 1.0 / rate
		if c.par.Outactive.eval():
			_send()
		S['touches'] = []


def closest():
	"""(index, object) with the smallest floor distance, or (-1, None)."""
	best = (-1, None)
	for i, o in sorted(S['objects'].items()):
		if best[1] is None or o['cm'] < best[1]['cm']:
			best = (i, o)
	return best


def signals():
	"""Numbers for the 'signals' Script CHOP (one channel each)."""
	sig = {}
	sig['active'] = S['active']
	sig['live'] = 1 if S['live'] else 0
	sig['sim'] = 1 if S['sim'] and not S['live'] else 0
	sig['source'] = S['source']
	sig['tx'], sig['ty'], sig['tz'] = S['pos']
	sig['heading'] = S['yaw']
	sig['vx'], sig['vy'], sig['vz'] = S['vel']
	sig['speed'] = S['speed']
	sig['accel'] = S['accel']
	sig['energy'] = _clamp01(S['speed'] / 1.2) if S['active'] else 0.0
	sig['look'] = S['look'][0]
	sig['light_on'] = S['look'][1]
	sig['marks_source'] = S['marks'][4]
	sig['uwb_residual'] = S['uwb'][0]
	sig['input_age'] = S['input_age']
	u = S['uwb_in']
	sig['uwb_live'] = 1 if uwb_live() else 0
	sig['uwb_x'], sig['uwb_y'], sig['uwb_z'] = u['pos']
	sig['uwb_rate'] = u['rate'] if uwb_live() else 0.0
	sig['exh_phase'] = S['exh'][0]
	sig['exh_seconds'] = S['exh'][1]
	sig['moving'] = 1 if S['active'] and S['speed'] > 0.15 else 0
	sig['haptic'] = S['near_int'] if S['active'] else 0.0
	sig['contact'] = S['near_contact'] if S['active'] else 0
	i, o = closest()
	sig['closest_index'] = i
	sig['closest_prox'] = o['prox'] if o else 0.0
	sig['closest_cm'] = o['cm'] if o else -1.0
	for k, o in sorted(S['objects'].items()):
		sig['obj%d_prox' % k] = o['prox']
		sig['obj%d_cm' % k] = o['cm']
		sig['obj%d_approach' % k] = o['approach'] if S['active'] else 0.0
	return sig


def _tables():
	t = op('audience')
	if t is not None:
		src = source_name()
		mode = '실시간' if S['live'] else ('시뮬레이션' if S['sim'] else '신호 없음')
		mk = S['marks']
		rows = [['name', 'value'], ['mode', mode], ['active', S['active']], ['walk', S['walk']], ['source', src],
		        ['input_age_s', '%.2f' % S['input_age']], ['scan', S['scan']],
		        ['look', '%s%s' % (S['look'][2], '' if S['look'][1] else ' (꺼짐)')],
		        ['marks', ('A(%.2f,%.2f) B(%.2f,%.2f) %s' % (mk[0], mk[1], mk[2], mk[3], '휴대폰' if mk[4] == 2 else '스캔')) if mk[4] else '없음'],
		        ['uwb_quality', ('잔차 %.2f m · 앵커 %d' % (S['uwb'][0], S['uwb'][1])) if S['uwb'][2] else '-'],
		        ['x_m', '%.3f' % S['pos'][0]], ['y_m', '%.3f' % S['pos'][1]], ['z_m', '%.3f' % S['pos'][2]],
		        ['heading_deg', '%.1f' % S['yaw']], ['speed_mps', '%.3f' % S['speed']],
		        ['nearest_id', S['near_id']], ['nearest_name', S['near_name']], ['nearest_cm', '%.1f' % S['near_cm']],
		        ['haptic', '%.3f' % S['near_int']], ['contact', S['near_contact']], ['osc_messages', S['msgs']],
		        ['uwb_in', ('%.1f %.1f %.1f cm · %.0f Hz' % (S['uwb_in']['pos'][0], S['uwb_in']['pos'][1], S['uwb_in']['pos'][2], S['uwb_in']['rate'])) if uwb_live() else '-'],
		        ['uwb_forwarded', S['uwb_in']['fwd']], ['uwb_peer', S['uwb_in']['peer']],
		        ['exhibition', ('%d · %.0f s · %s' % (S['exh'][0], S['exh'][1], S['exh'][3])) if S['exh'][0] >= 0 else '-']]
		t.clear()
		for r in rows:
			t.appendRow(r)
	t = op('objects')
	if t is not None:
		t.clear()
		t.appendRow(['index', 'id', 'name', 'label', 'floor_cm', 'hand_cm', 'proximity', 'approach_cmps', 'cx', 'cy', 'cz', 'radius_cm', 'x0', 'y0', 'x1', 'y1'])
		for k, o in sorted(S['objects'].items()):
			sh = S['shapes'].get(k) or ['', '', '', '']
			t.appendRow([k, o['id'], o['name'], o['label'], '%.1f' % o['cm'], '%.1f' % o['hand'], '%.3f' % o.get('prox', 0.0),
			             '%.1f' % o['approach'], '%.2f' % o['c'][0], '%.2f' % o['c'][1], '%.2f' % o['c'][2], '%.0f' % o['r']] +
			            [('%.2f' % v) if v != '' else '' for v in sh[:4]])


def _monitor():
	c = comp()
	mode = '실시간 (언리얼 OSC)' if S['live'] else ('시뮬레이션 — 언리얼 신호 없음' if S['sim'] else '신호 없음 — 언리얼 Play를 누르세요')
	lines = ['PHONE TWIN · TouchDesigner',
	         '입력: OSC :%d  ·  %s' % (int(c.par.Inport.eval()), mode),
	         '출력: OSC → %s:%d %s' % (c.par.Outhost.eval(), int(c.par.Outport.eval()), '' if c.par.Outactive.eval() else '(꺼짐)')]
	extra = '언리얼 빛: %s%s' % (S['look'][2] or '-', '' if S['look'][1] else ' (꺼짐)')
	if S['marks'][4]:
		extra += '  ·  A·B %s (%.2f m)' % ('휴대폰' if S['marks'][4] == 2 else '스캔', math.hypot(S['marks'][2] - S['marks'][0], S['marks'][3] - S['marks'][1]))
	if S['uwb'][2]:
		extra += '  ·  UWB 잔차 %.2f m, 앵커 %d' % (S['uwb'][0], S['uwb'][1])
	lines.append(extra)
	# the UWB tag through TouchDesigner (Uwbin): what arrives and that it goes on to Unreal
	u = S['uwb_in']
	if not c.par.Uwbin.eval():
		lines.append('UWB: TD가 받지 않음 (Uwbin 꺼짐 — 라즈베리파이 → 언리얼 직접)')
	elif uwb_live():
		lines.append('UWB :%d (%.1f, %.1f, %.1f) cm · %.0f Hz · %s → 언리얼 %s:%d%s' % (
			int(c.par.Uwbport.eval()), u['pos'][0], u['pos'][1], u['pos'][2], u['rate'], u['peer'] or '?',
			c.par.Outhost.eval(), int(c.par.Outport.eval()), '' if c.par.Uwbforward.eval() else ' (넘기기 꺼짐)'))
	else:
		lines.append('UWB :%d 대기 (게이트웨이 → TD → 언리얼 :%d)%s' % (
			int(c.par.Uwbport.eval()), int(c.par.Outport.eval()), (' · 마지막 %.0f초 전' % (absTime.seconds - u['at'])) if u['count'] else ''))
	if S['exh'][0] >= 0:
		ph = ['관객 기다리는 중', '체험 중', '지난 체험'][max(0, min(2, S['exh'][0]))]
		lines.append('전시 모드: %s · %.0f초%s' % (ph, S['exh'][1], ('  ·  ZOOM %s (먼지 걷힘 %.0f%%)' % (S['exh'][3], S['exh'][4] * 100)) if S['exh'][2] >= 0 else ''))
	if not S['active']:
		lines.append('대기 중 (%s) — 휴대폰에서 "걷기 테스트 시작"을 누르면 시작합니다' % source_name())
	else:
		lines.append('관객 (%s)  x %.2f  y %.2f  z %.2f m  ·  %.2f m/s' % (source_name(), S['pos'][0], S['pos'][1], S['pos'][2], S['speed']))
		if S['near_cm'] >= 0:
			lines.append('진동: %s %.1f cm · 세기 %d%%%s' % (S['near_name'], S['near_cm'], round(S['near_int'] * 100), ' · 접촉' if S['near_contact'] else ''))
		for k, o in sorted(S['objects'].items()):
			bar = '█' * int(round(o['prox'] * 10))
			lines.append('%2d %-10s %6.0f cm  %-10s %+6.0f cm/s' % (k, o['name'][:10], o['cm'], bar, o['approach']))
	text = '\n'.join(lines)
	m = op('monitor')
	if m is not None and m.text != text:
		m.text = text
	v = op('status_view')
	if v is not None:
		try:
			v.par.text = text
		except Exception:
			pass


def _send():
	out = op('osc_out')
	if out is None:
		return
	send = out.sendOSC
	act = 1 if S['active'] else 0
	send('/td/state', [act, 1 if S['live'] else 0, 1 if (S['sim'] and not S['live']) else 0, len(S['objects'])])
	send('/td/input', [S['source'], source_name()])
	send('/td/look', [S['look'][0], S['look'][1], S['look'][2]])
	send('/td/marks', list(S['marks']))
	u = S['uwb_in']
	if u['count']:
		age = absTime.seconds - u['at']
		send('/td/uwb', [u['pos'][0], u['pos'][1], u['pos'][2], u['rate'] if age < 1.0 else 0.0, age, 1 if age < 1.0 else 0])
		if u['peer'] and absTime.seconds - S['peerAt'] > 1.0:
			S['peerAt'] = absTime.seconds
			send('/td/uwbpeer', [u['peer']])
	if not act:
		return
	p, v = S['pos'], S['vel']
	send('/td/audience', [p[0], p[1], p[2], S['speed'], S['yaw']])
	send('/td/velocity', [v[0], v[1], v[2], S['accel']])
	send('/td/energy', [_clamp01(S['speed'] / 1.2)])
	i, o = closest()
	if o:
		send('/td/nearest', [i, o['id'], o['prox'], o['cm'], o['name']])
	prox = []
	for k, o in sorted(S['objects'].items()):
		send('/td/object/%d' % k, [o['prox'], o['cm'], o['approach'], o['id'], o['name']])
		prox.append(o['prox'])
	if prox:
		send('/td/proximity', prox)
	for t in S['touches']:
		send('/td/touch', t)


def _par(name, default):
	try:
		return float(getattr(comp().par, name).eval())
	except Exception:
		return default


def view():
	"""(cx, cy, ext) of the top view: fits floor mark A and the objects; grows (and restarts the trail) only when the audience walks out of it."""
	xs, ys = [0.0], [0.0]
	for k, o in S['objects'].items():
		sh = S['shapes'].get(k)
		if sh:   # the real footprint; a big circle around a wall would blow the view up
			xs += [sh[0], sh[2]]
			ys += [sh[1], sh[3]]
			continue
		r = o['r'] / 100
		xs += [o['c'][0] - r, o['c'][0] + r]
		ys += [o['c'][1] - r, o['c'][1] + r]
	if S['marks'][4]:
		xs.append(S['marks'][2])
		ys.append(S['marks'][3])
	v = S['view']
	key = (len(S['objects']), S['scan'], len(S['shapes']), S['marks'][4])
	if v is None or v[3] != key:
		cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
		v = (cx, cy, max(max(xs) - min(xs), max(ys) - min(ys), 3.0) * 1.2, key)
		S['view'], S['glow'], S['lastPx'] = v, None, None
	if S['active']:
		x, y = S['pos'][0], S['pos'][1]
		if abs(x - v[0]) > v[2] * 0.45 or abs(y - v[1]) > v[2] * 0.45:
			xs.append(x)
			ys.append(y)
			cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
			v = (cx, cy, max(max(xs) - min(xs), max(ys) - min(ys), 3.0) * 1.3, key)
			S['view'], S['glow'], S['lastPx'] = v, None, None
	return v[:3]


TRAIL_SIZE = 512


def _trail(dt, now):
	"""Fades the light trail and paints the newest piece of the walk into it (numpy, every frame)."""
	import numpy as np
	W = TRAIL_SIZE
	cx, cy, ext = view()
	if S['glow'] is None:
		S['glow'] = np.zeros((W, W, 3), np.float32)
	g = S['glow']
	fade = max(0.2, _par('Trailfade', 6.0))
	if dt > 0:
		g *= math.exp(-dt * math.log(2) / fade)   # Trailfade = seconds until the light is half as bright
	S['flashes'] = [f for f in S['flashes'] if now - f['at'] < 2.5]
	if not S['active']:
		S['lastPx'] = None
		return
	sc = W / ext
	X, Y = (S['pos'][0] - cx) * sc + W / 2, (S['pos'][1] - cy) * sc + W / 2
	# colour: a slow cool drift (cyan -> violet), warmer near objects, brighter when walking faster
	i, o = closest()
	warm = o['prox'] if o else 0.0
	hue = 0.5 + 0.12 * math.sin(now * 0.07)
	r, gg, b = _hsv(hue - 0.42 * warm, 0.65 - 0.25 * warm, 1.0)
	energy = 0.55 + 0.45 * _clamp01(S['speed'] / 1.2)
	glow = max(0.0, _par('Trailglow', 1.0))
	col = np.array([r, gg, b], np.float32) * energy * glow
	width = max(2.0, _par('Trailwidth', 14.0) / 100 * sc)
	if S['lastPx'] is not None:
		x0, y0 = S['lastPx']
		if math.hypot(X - x0, Y - y0) < W * 0.25:   # a jump (lost tracking) is not drawn as a streak
			_stamp(g, x0, y0, X, Y, width * 0.5, col)
	else:
		_stamp(g, X, Y, X, Y, width * 0.5, col)
	S['lastPx'] = (X, Y)
	for f in S['flashes']:
		if not f.get('done'):
			f['done'] = True
			fx, fy = (f['x'] - cx) * sc + W / 2, (f['y'] - cy) * sc + W / 2
			_stamp(g, fx, fy, fx, fy, width * 1.6, np.array([1.0, 0.78, 0.45], np.float32) * f['s'] * glow)


def _hsv(h, s, v):
	import colorsys
	return colorsys.hsv_to_rgb(h % 1.0, max(0.0, min(1.0, s)), v)


def _stamp(buf, x0, y0, x1, y1, sigma, col):
	"""Soft line (gaussian across) from (x0,y0) to (x1,y1), kept with max() so standing still never over-brightens."""
	import numpy as np
	H, W = buf.shape[:2]
	pad = sigma * 3 + 1
	bx0, bx1 = max(0, int(min(x0, x1) - pad)), min(W, int(max(x0, x1) + pad) + 1)
	by0, by1 = max(0, int(min(y0, y1) - pad)), min(H, int(max(y0, y1) + pad) + 1)
	if bx0 >= bx1 or by0 >= by1:
		return
	yy, xx = np.mgrid[by0:by1, bx0:bx1].astype(np.float32)
	dx, dy = x1 - x0, y1 - y0
	L2 = dx * dx + dy * dy
	t = np.clip(((xx - x0) * dx + (yy - y0) * dy) / L2, 0, 1) if L2 > 1e-6 else 0.0
	d2 = (xx - (x0 + t * dx)) ** 2 + (yy - (y0 + t * dy)) ** 2
	a = np.exp(-d2 / (2 * sigma * sigma))[..., None]
	sub = buf[by0:by1, bx0:bx1]
	np.maximum(sub, a * col, out=sub)


def draw_trail():
	"""'light_trail' Script TOP: the glowing walk on black, a bright core where the audience is now, ripples where it touched."""
	import numpy as np
	W = TRAIL_SIZE
	g = S['glow'] if S['glow'] is not None else np.zeros((W, W, 3), np.float32)
	img = np.zeros((W, W, 4), np.float32)
	img[..., :3] = g
	now = absTime.seconds
	if S['flashes'] and S['view'] is not None:
		cx, cy, ext = S['view'][:3]
		sc = W / ext
		yy, xx = np.mgrid[0:W, 0:W].astype(np.float32)
		for f in S['flashes']:
			age = now - f['at']
			fx, fy = (f['x'] - cx) * sc + W / 2, (f['y'] - cy) * sc + W / 2
			rad, w = 8 + age * 0.55 * sc, 3.0
			ring = np.exp(-((np.sqrt((xx - fx) ** 2 + (yy - fy) ** 2) - rad) ** 2) / (2 * w * w)) * max(0.0, 1 - age / 2.5) * f['s']
			img[..., 0] += ring * 1.0
			img[..., 1] += ring * 0.78
			img[..., 2] += ring * 0.45
	if S['active'] and S['lastPx'] is not None:
		x, y = S['lastPx']
		core = np.zeros((W, W, 3), np.float32)
		_stamp(core, x, y, x, y, 5.0, np.array([1.0, 1.0, 1.0], np.float32))
		img[..., :3] += core
	img[..., 3] = np.clip(img[..., :3].max(axis=2), 0, 1)
	return img


def draw_map(size=512):
	"""Top view (Script TOP): grid 1 m, A, objects (filled by proximity), lines to the audience, trail, audience + heading."""
	import numpy as np
	W = H = int(size)
	img = np.zeros((H, W, 4), np.float32)
	img[..., 0], img[..., 1], img[..., 2], img[..., 3] = 0.035, 0.05, 0.075, 1.0
	objs = [o for _, o in sorted(S['objects'].items())]
	act = S['active']
	cx, cy, ext = view()   # same framing as the light trail, so the two line up when composited
	sc = W / ext

	def px(x, y):
		return (x - cx) * sc + W / 2, (y - cy) * sc + H / 2   # row 0 is the bottom in TouchDesigner: +Y is up

	def blend(x0, x1, y0, y1, mask_fn, color, alpha):
		x0, x1, y0, y1 = max(0, int(x0)), min(W, int(x1) + 1), max(0, int(y0)), min(H, int(y1) + 1)
		if x0 >= x1 or y0 >= y1:
			return
		yy, xx = np.mgrid[y0:y1, x0:x1].astype(np.float32)
		m = mask_fn(xx, yy)
		sub = img[y0:y1, x0:x1, :3]
		sub[m] = sub[m] * (1 - alpha) + np.array(color, np.float32) * alpha

	def disc(x, y, rp, color, alpha=1.0):
		X, Y = px(x, y)
		blend(X - rp, X + rp, Y - rp, Y + rp, lambda xx, yy: (xx - X) ** 2 + (yy - Y) ** 2 <= rp * rp, color, alpha)

	def ring(x, y, rp, w, color, alpha=1.0):
		X, Y = px(x, y)
		blend(X - rp - w, X + rp + w, Y - rp - w, Y + rp + w, lambda xx, yy: np.abs(np.sqrt((xx - X) ** 2 + (yy - Y) ** 2) - rp) <= w, color, alpha)

	def line(x0, y0, x1, y1, color, alpha=1.0, w=1):
		X0, Y0 = px(x0, y0)
		X1, Y1 = px(x1, y1)
		n = int(max(abs(X1 - X0), abs(Y1 - Y0))) + 1
		xs_ = np.clip(np.linspace(X0, X1, n).astype(int), 0, W - 1)
		ys_ = np.clip(np.linspace(Y0, Y1, n).astype(int), 0, H - 1)
		for d in range(-(w // 2), w // 2 + 1):
			yy = np.clip(ys_ + d, 0, H - 1)
			img[yy, xs_, :3] = img[yy, xs_, :3] * (1 - alpha) + np.array(color, np.float32) * alpha

	# 1 m grid
	for gx in range(int(math.floor(cx - ext / 2)), int(math.ceil(cx + ext / 2)) + 1):
		X = int(px(gx, 0)[0])
		if 0 <= X < W:
			img[:, X, :3] = (0.09, 0.13, 0.17) if gx else (0.15, 0.3, 0.2)
	for gy in range(int(math.floor(cy - ext / 2)), int(math.ceil(cy + ext / 2)) + 1):
		Y = int(px(0, gy)[1])
		if 0 <= Y < H:
			img[Y, :, :3] = (0.09, 0.13, 0.17) if gy else (0.15, 0.3, 0.2)
	def rect(x0, y0, x1, y1, color, alpha, w=None):
		"""Filled (w None) or outlined footprint, room frame metres."""
		X0, Y0 = px(x0, y0)
		X1, Y1 = px(x1, y1)
		X0, X1 = min(X0, X1), max(X0, X1)
		Y0, Y1 = min(Y0, Y1), max(Y0, Y1)
		if w is None:
			blend(X0, X1, Y0, Y1, lambda xx, yy: np.ones_like(xx, bool), color, alpha)
		else:
			blend(X0 - w, X1 + w, Y0 - w, Y1 + w, lambda xx, yy: ~((xx > X0 + w) & (xx < X1 - w) & (yy > Y0 + w) & (yy < Y1 - w)), color, alpha)

	# floor marks: A green (origin), B blue, arrow A -> B (= +X, "앞")
	mk = S['marks']
	if mk[4]:
		line(mk[0], mk[1], mk[2], mk[3], (0.9, 0.95, 1.0), 0.8, 2)
		disc(mk[2], mk[3], 5, (0.25, 0.55, 1.0))
		disc(mk[0], mk[1], 6, (0.2, 0.83, 0.4))
	else:
		disc(0, 0, 5, (0.2, 0.83, 0.4))   # floor mark A

	rng = max(1.0, float(comp().par.Proxrange.eval())) / 100
	near_id = S['near_id'] if act else None
	for k, o in sorted(S['objects'].items()):
		r = max(3.0, o['r'] / 100 * sc)
		pr = o.get('prox', 0.0)
		hot = o['id'] == near_id
		edge = (1.0, 0.25, 0.15) if hot else (0.98, 0.8, 0.08)
		sh = S['shapes'].get(k)
		if sh:   # the collision's real extent on the floor
			rect(sh[0], sh[1], sh[2], sh[3], (0.98, 0.8, 0.08), 0.12 + 0.6 * pr)
			rect(sh[0], sh[1], sh[2], sh[3], edge, 1.0, 1.2)
		else:
			disc(o['c'][0], o['c'][1], r, (0.98, 0.8, 0.08), 0.12 + 0.6 * pr)
			ring(o['c'][0], o['c'][1], r, 1.2, edge)
		if act and pr > 0:
			line(S['pos'][0], S['pos'][1], o['c'][0], o['c'][1], (1.0, 0.75 - 0.5 * pr, 0.2), 0.35 + 0.65 * pr, 1 + int(pr * 3))
	if act:
		x, y = S['pos'][0], S['pos'][1]
		ring(x, y, rng * sc, 1.0, (0.13, 0.83, 0.93), 0.25)   # Proxrange
		h = math.radians(S['yaw'])
		line(x, y, x + 0.45 * math.cos(h), y + 0.45 * math.sin(h), (1, 1, 1), 1.0, 2)
		disc(x, y, 9, (0.13, 0.83, 0.93))
		if S['near_contact']:
			ring(x, y, 14, 2, (1.0, 0.2, 0.15))
	return img
