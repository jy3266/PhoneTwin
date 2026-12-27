// The calm built-in sounds (Unreal PhoneTwinCalmSound.cpp = Android CalmSynth.java) as an AudioWorklet: a pad while the hand comes
// close, a chime when it touches. Made from CalmSynth.java; a change there belongs here too.
const f = (...v) => v, fill = (v, rest) => [0, 1, 2, 3].map((k) => (k < v.length ? v[k] : rest));
const note = (degree, octave) => [146.83, 164.81, 185.00, 220.00, 246.94][((degree % 5) + 5) % 5] * 2 ** (octave - 3);
const BOWL = [1, 2.71, 5.15], GLASS = [1, 2.32, 4.25, 6.63], WOOD = [1, 3.93, 9.24], TINE = [1, 5.4, 13.1], STRING = [1, 2, 3, 4], GONG = [1, 1.47, 2.09, 2.56];
class Voice {
  constructor(key, idea) { Object.assign(this, { key, idea, air: 0, airHz: 800, drops: 0, attack: 0.008 }); }
  pad(hz, r, a, beat, swell) { return Object.assign(this, { padHz: hz, beat, swell, padRatio: fill(r, 0), padAmp: fill(a, 0) }); }
  airNoise(amount, hz) { return Object.assign(this, { air: amount, airHz: hz }); }
  rain(perSecond) { this.drops = perSecond; return this; }
  bell(hz, r, a, decay, attack = 0.008) { return Object.assign(this, { bellHz: hz, attack, bellRatio: fill(r, 0), bellAmp: fill(a, 0), bellDecay: fill(decay, 1) }); }
}
const CRC = new Int32Array(256);
for (let i = 0; i < 256; i++) { let c = i << 24; for (let j = 0; j < 8; j++) c = c & 0x80000000 ? (c << 1) ^ 0x04c11db7 : c << 1; CRC[i] = c; }
function ueHash(s) {
  let h = 0;
  for (let i = 0; i < s.length; i++) {
    let ch = s.charCodeAt(i); if (ch >= 97 && ch <= 122) ch -= 32;
    h = (h >>> 8) ^ CRC[(h ^ (ch & 255)) & 255]; h = (h >>> 8) ^ CRC[(h ^ (ch >>> 8)) & 255];
  }
  return h | 0;
}
export function voiceFor(label) {
  const l = String(label || '').replace(/[A-Z]/g, (c) => c.toLowerCase()).trim();
  switch (l) {
            case "cup": case "vase": case "bowl":
                return new Voice("cup", "찻잔·그릇 → 싱잉볼처럼 낮게 울리는 허밍 · 닿으면 도자기 종")
                    .pad(note(3, 2), f(1, 2, 2.76), f(1, .3, .18), .35, .07).airNoise(.04, 900)
                    .bell(note(3, 5), f(1, 2.76, 5.4, 8.93), f(1, .45, .2, .08), f(4, 1.8, .8, .35));
            case "bottle": case "wine glass":
                return new Voice("bottle", "유리병 → 병 입구를 부는 숨결 · 닿으면 유리 풍경")
                    .pad(note(0, 3), f(1, 2, 3), f(.55, .15, .05), .2, .11).airNoise(.5, 1500)
                    .bell(note(0, 5), GLASS, f(1, .5, .25, .1), f(3.5, 1.4, .6, .3));
            case "keyboard":
                return new Voice("keyboard", "키보드 → 타자 소리를 닮은 잔잔한 빗방울 · 닿으면 나무 마림바")
                    .pad(note(1, 2), f(1, 1.5, 2, 3), f(.7, .3, .25, .08), .25, .06).airNoise(.2, 600).rain(3)
                    .bell(note(1, 4), WOOD, f(1, .22, .05), f(1.6, .4, .12), .004);
            case "mouse":
                return new Voice("mouse", "마우스 → 작은 클릭이 물방울로 · 닿으면 칼림바")
                    .pad(note(2, 3), f(1, 2), f(.5, .15), .3, .09).airNoise(.08, 900).rain(1.2)
                    .bell(note(2, 4), TINE, f(1, .18, .05), f(2, .4, .15));
            case "tv": case "monitor":
                return new Voice("tv", "TV → 화면의 웅웅거림을 따뜻한 전자 패드로 · 닿으면 전자 피아노")
                    .pad(note(4, 2), f(1, 2, 3, 4), f(1, .4, .22, .1), .5, .05).airNoise(.03, 3000)
                    .bell(note(4, 4), f(1, 2, 3, 4.01), f(1, .35, .12, .05), f(2.8, 1.3, .6, .3));
            case "laptop":
                return new Voice("laptop", "노트북 → 팬 바람과 화면 빛 · 닿으면 맑은 전자 종")
                    .pad(note(3, 2), f(1, 2, 4), f(.9, .35, .12), .3, .06).airNoise(.12, 1800)
                    .bell(note(3, 4), f(1, 2, 3, 4.2), f(1, .3, .1, .05), f(2.5, 1.2, .5, .25));
            case "remote": case "cell phone":
                return new Voice("remote", "리모컨·휴대폰 → 작은 신호음을 부드러운 사인파로 · 닿으면 유리 방울")
                    .pad(note(4, 3), f(1, 2), f(.4, .1), .4, .1)
                    .bell(note(4, 4), f(1, 5.4), f(1, .15), f(1.5, .3));
            case "book":
                return new Voice("book", "책 → 종이를 넘기는 바람결 · 닿으면 하프")
                    .pad(note(0, 2), f(1, 2, 3), f(.7, .25, .1), .2, .07).airNoise(.45, 450)
                    .bell(note(0, 4), STRING, f(1, .5, .25, .12), f(2.4, 1.5, .9, .5), .003);
            case "backpack": case "handbag": case "suitcase": case "teddy bear":
                return new Voice("backpack", "가방·천 → 천이 스치는 부드러운 바람 · 닿으면 낮은 현")
                    .pad(note(1, 2), f(1, 2), f(.6, .2), .2, .09).airNoise(.5, 350)
                    .bell(note(1, 3), STRING, f(1, .45, .2, .1), f(2.2, 1.4, .8, .4), .004);
            case "chair": case "bench": case "dining table": case "desk":
                return new Voice("chair", "의자·탁자 → 나무의 낮은 울림(첼로 같은 드론) · 닿으면 나무 마림바")
                    .pad(note(0, 2), f(1, 2, 3, 4), f(1, .5, .28, .12), .22, .05).airNoise(.05, 500)
                    .bell(note(0, 3), WOOD, f(1, .25, .06), f(2, .5, .15), .004);
            case "potted plant":
                return new Voice("potted plant", "화분 → 잎을 흔드는 바람 · 닿으면 칼림바")
                    .pad(note(3, 2), f(1, 1.5, 2), f(.5, .2, .2), .3, .1).airNoise(.4, 2200)
                    .bell(note(3, 4), TINE, f(1, .2, .06), f(2.4, .5, .2));
            case "bed": case "couch":
                return new Voice("bed", "침대·소파 → 잠든 숨결처럼 천천히 부풀었다 가라앉는 소리 · 닿으면 낮은 징")
                    .pad(note(0, 2), f(1, 2, 3), f(.8, .25, .08), .15, .1).airNoise(.35, 400)
                    .bell(note(0, 3), GONG, f(1, .5, .3, .2), f(6, 4, 2.5, 1.5), .02);
            case "clock":
                return new Voice("clock", "시계 → 째깍임을 느린 물방울로 · 닿으면 작은 종")
                    .pad(note(2, 2), f(1, 2), f(.6, .2), .25, .06).rain(1)
                    .bell(note(2, 5), BOWL, f(1, .35, .12), f(3, 1.4, .6));
            case "sink": case "toilet":
                return new Voice("sink", "물가 → 고요한 물결과 물방울 · 닿으면 맑은 종")
                    .pad(note(0, 3), f(1, 1.5), f(.45, .15), .2, .08).airNoise(.3, 700).rain(2)
                    .bell(note(0, 5), BOWL, f(1, .35, .12), f(3.5, 1.6, .7));
            case "surface":
                return new Voice("surface", "벽·바닥 → 공간의 잔잔한 물결 · 닿으면 싱잉볼")
                    .pad(note(0, 3), f(1, 1.5, 2), f(.5, .2, .15), .2, .06).airNoise(.25, 700)
                    .bell(note(0, 4), BOWL, f(1, .35, .12), f(5, 2.5, 1));
            default:
                const deg = (ueHash(l) >>> 0) % 5;
                return new Voice(l, "사물 → 싱잉볼 허밍 · 닿으면 싱잉볼 종")
                    .pad(note(deg, 2), f(1, 2, 2.71), f(.8, .3, .15), .3, .07).airNoise(.1, 800)
                    .bell(note(deg, 4), BOWL, f(1, .4, .15), f(4, 2, .8));
        }
}

export class CalmSynth {
  constructor(v, rate) {
    const P2 = 2 * Math.PI; this.rate = rate; this.pads = [];
    let sum = 0; for (let k = 0; k < 4; k++) if (v.padRatio[k] > 0) sum += v.padAmp[k];
    for (let k = 0; k < 4; k++) if (v.padRatio[k] > 0) for (let c = 0; c < 2; c++)
      this.pads.push({ s: P2 * (v.padHz * v.padRatio[k] + c * v.beat * (1 + 0.3 * k)) / rate, p: c * 1.3 + k * 0.7, g: v.padAmp[k] / Math.max(sum, 1e-3) * 0.5 });
    let bs = 0; for (let k = 0; k < 4; k++) if (v.bellRatio[k] > 0) bs += v.bellAmp[k];
    this.bells = [0, 1, 2, 3].map((k) => ({ s: P2 * v.bellHz * v.bellRatio[k] / rate, p: 0, g: 0, base: v.bellRatio[k] > 0 ? v.bellAmp[k] / Math.max(bs, 1e-3) : 0, mul: Math.exp(-6.9078 / (Math.max(0.05, v.bellDecay[k]) * rate)) }));
    this.envCoef = 1 - Math.exp(-1 / (0.8 * rate)); this.swellStep = P2 * v.swell / rate; this.air = v.air; this.airCoef = 1 - Math.exp(-2 * Math.PI * v.airHz / rate);
    this.dropProb = v.drops / rate; this.dropMul = Math.exp(-6.9078 / (0.25 * rate)); this.dropHz = v.padHz * 8; this.attackStep = 1 / Math.max(1, v.attack * rate);
    this.attack = 1; this.pending = 0; this.near = 0; this.env = 0; this.swell = 0; this.lp1 = 0; this.lp2 = 0; this.dropGain = 0; this.dropPhase = 0; this.dropStep = 0;
    this.rng = (22222 + ueHash(v.key)) | 0;
    this.comb = [1116, 1188, 1277, 1356].map((n) => ({ b: new Float32Array(Math.floor(n * rate / 44100)), i: 0, l: 0 }));
    this.pass = [556, 441].map((n) => ({ b: new Float32Array(Math.floor(n * rate / 44100)), i: 0 }));
  }
  touch(s) { this.pending = Math.max(0, Math.min(1, s)); this.attack = 0; }
  noise() { this.rng = (Math.imul(this.rng, 1664525) + 1013904223) | 0; return (this.rng >>> 8) / 8388608 - 1; }
  render(out) {
    const P2 = 2 * Math.PI, penta = [1, 1.125, 1.25, 1.5, 1.6667, 2];
    for (let i = 0; i < out.length; i++) {
      this.env += (this.near - this.env) * this.envCoef; this.swell += this.swellStep; if (this.swell > P2) this.swell -= P2;
      const env = this.env, sw = 0.75 + 0.25 * Math.sin(this.swell); let pad = 0, a = 0, drop = 0, bell = 0;
      if (env > 1e-4) {
        for (const q of this.pads) { pad += Math.sin(q.p) * q.g; q.p += q.s; if (q.p > P2) q.p -= P2; }
        pad *= env * sw * 0.3;
        if (this.air > 0) { this.lp1 += this.airCoef * (this.noise() - this.lp1); this.lp2 += this.airCoef * (this.lp1 - this.lp2); a = this.lp2 * this.air * env * sw * 0.35 / Math.sqrt(this.airCoef); }
        if (this.dropProb > 0 && env > 0.02 && this.noise() * 0.5 + 0.5 < this.dropProb) {
          this.dropGain = 0.1 * (0.4 + 0.6 * (this.noise() * 0.5 + 0.5)) * env; this.dropStep = P2 * this.dropHz * penta[Math.min(5, Math.floor((this.noise() * 0.5 + 0.5) * 6))] / this.rate; this.dropPhase = 0;
        }
      }
      if (this.dropGain > 1e-5) { drop = Math.sin(this.dropPhase) * this.dropGain; this.dropPhase += this.dropStep; this.dropGain *= this.dropMul; }
      if (this.attack < 1) { for (const b of this.bells) b.g = Math.min(b.g + b.base * this.pending * this.attackStep, b.base * 1.5); this.attack += this.attackStep; }
      for (const b of this.bells) { if (b.g < 1e-5) continue; bell += Math.sin(b.p) * b.g; b.p += b.s; if (b.p > P2) b.p -= P2; b.g *= b.mul; }
      const dry = pad + a + drop + bell * 0.32; let rev = 0;
      for (const c of this.comb) { const y = c.b[c.i]; c.l = y * 0.75 + c.l * 0.25; c.b[c.i] = dry * 0.03 + c.l * 0.84; rev += y; if (++c.i >= c.b.length) c.i = 0; }
      for (const c of this.pass) { const b = c.b[c.i], y = b - rev; c.b[c.i] = rev + b * 0.5; rev = y; if (++c.i >= c.b.length) c.i = 0; }
      const y = Math.max(-3, Math.min(3, dry * 0.85 + rev * 0.5)); out[i] = y * (27 + y * y) / (27 + 9 * y * y);
    }
  }
}
if (typeof registerProcessor === 'function') {
  registerProcessor('pt-calm', class extends AudioWorkletProcessor {
    constructor(o) {
      super(); this.s = new CalmSynth(voiceFor(o.processorOptions.label), sampleRate); this.quiet = 0; this.dead = false;
      this.port.onmessage = (e) => { if (e.data.near != null) this.s.near = Math.max(0, Math.min(1, e.data.near)); if (e.data.touch) this.s.touch(e.data.touch); if (e.data.stop) this.dead = true; this.quiet = 0; };
    }
    process(inputs, outputs) {
      const out = outputs[0][0];
      if (this.quiet < 40) { this.s.render(out); let p = 0; for (let i = 0; i < out.length; i++) p = Math.max(p, Math.abs(out[i])); this.quiet = p < 1e-4 && this.s.near === 0 ? this.quiet + 1 : 0; }
      return !this.dead;
    }
  });
}
