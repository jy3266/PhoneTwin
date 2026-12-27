// The look of Unreal's exhibition mode (PhoneTwinMaterial.cpp: GExhReveal, GExhTouchLight, GExhPointsColour, GExhBits*, GExhDustCode,
// GExhDepthShade) as WebGL2 shaders. Same names and numbers as there, so a change on one side is easy to carry over.
// Everything is in the actor frame L: centimetres, Z up, origin at A (exhibition.js, frameOf).

const HEAD = /* glsl */`precision highp float; precision highp int; precision highp sampler3D;`;

// where is the dust off: Rv (now, ever), the light of a touch (Wl here now, Wc its front), M = how bare
const REVEAL = /* glsl */`
uniform sampler3D uRev; uniform vec4 uRV0; uniform vec3 uRVN;           // grid min xyz + cell cm, voxels
uniform vec4 uEA, uEB, uEL, uEH, uEG, uEX, uEF, uFB; uniform vec3 uFH;  // PT_EA … PT_FH of the Unreal material
uniform vec4 uW[4]; uniform vec4 uWA, uWP;                              // touches: xyz + seconds since; strengths; reach, seconds, linger, gain
float h13(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453); }
vec2 revealAt(vec3 L) {
  vec3 g = (L - uRV0.xyz) / uRV0.w;
  if (any(lessThan(g, vec3(-0.5))) || any(greaterThan(g, uRVN + 0.5))) return vec2(0.0);
  return textureLod(uRev, g / uRVN, 0.0).rg;
}
float grainAt(vec3 L) {
  float s = 0.0, amp = 0.5, w = 0.0; vec3 X = L / 2.3;
  for (int o = 0; o < 2; o++) {
    vec3 I = floor(X), F = fract(X); F = F * F * (3.0 - 2.0 * F);
    float v = mix(mix(mix(h13(I), h13(I + vec3(1, 0, 0)), F.x), mix(h13(I + vec3(0, 1, 0)), h13(I + vec3(1, 1, 0)), F.x), F.y),
                  mix(mix(h13(I + vec3(0, 0, 1)), h13(I + vec3(1, 0, 1)), F.x), mix(h13(I + vec3(0, 1, 1)), h13(I + vec3(1, 1, 1)), F.x), F.y), F.z);
    s += v * amp; w += amp; amp *= 0.5; X = X * 2.13 + 17.3;
  }
  return s / w;
}
void touchLight(vec3 q, out float Wl, out float Wc) {
  Wl = 0.0; Wc = 0.0;
  float Wn = sin(q.x * 0.071 + q.y * 0.043) + sin(q.y * 0.089 - q.z * 0.057 + 1.7) + sin(q.z * 0.077 + q.x * 0.031 + 4.1);
  for (int i = 0; i < 4; i++) {
    if (uW[i].w < 0.0 || uWA[i] <= 0.0) continue;
    float Dw = max(0.0, length(q - uW[i].xyz) * (1.0 + 0.07 * Wn)), Fr = Dw / max(1.0, uWP.x);
    if (Fr > 1.3) continue;
    float Tau = uW[i].w - uWP.y * pow(Fr, 1.15);
    float Att = uWA[i] * exp(-Fr * Fr * 1.5) * (1.0 - smoothstep(0.9, 1.3, Fr));
    Wl = max(Wl, Att * (Tau < 0.0 ? exp(Tau * 2.6) : exp(-Tau / max(0.1, uWP.z))));
    Wc = max(Wc, Att * exp(-Tau * Tau * 2.2));
  }
}
vec3 grade(vec3 C1, float Full, float tone) {
  vec3 Gc = max(C1, vec3(0.0)); float Gl = dot(Gc, vec3(0.2126, 0.7152, 0.0722));
  Gc = max(mix(vec3(Gl), Gc, 1.0 + uEG.y * (0.3 + 0.7 * Full)), vec3(0.0));
  Gc = 0.18 * pow(max(Gc, vec3(1e-5)) / 0.18, vec3(1.0 + uEG.z * Full));
  Gc *= 1.0 + 3.0 * Full * exp(-Gl * 14.0);
  return Gc * mix(vec3(1.0), mix(vec3(0.6, 1.0, 1.3), vec3(1.32, 1.0, 0.64), smoothstep(0.02, 0.42, Gl)), tone * Full);
}
`;
const PROJECT = /* glsl */`
uniform mat4 modelViewMatrix, projectionMatrix; uniform float uPx;      // pixels per (cm / cm of depth)
uniform vec3 uCam;                                                      // camera in L
`;

export const POINTS_VS = /* glsl */`${HEAD}${REVEAL}${PROJECT}
in vec4 position; in vec4 aColor;                                       // position: 0..16383 in the box + class (0 unknown, 1-23 shade, 24-31 edge)
uniform vec3 uQMin, uQSize; uniform vec4 uEP;
flat out vec4 vA, vB, vC, vD, vE, vF; flat out vec3 vG;
void main() {
  vec3 L = uQMin + (position.xyz + 0.5) / 16384.0 * uQSize;
  float T = uEA.y, id = float(gl_VertexID % 65521);
  float Rnd = fract(sin(id * 12.9898) * 43758.5453), Rnd2 = fract(sin(id * 39.346 + 1.7) * 24634.6345);
  vec2 Rv = revealAt(L); float Pre = clamp(uEA.z, 0.0, 1.0), Wl, Wc; touchLight(L, Wl, Wc);
  float Rvm = max(max(mix(Rv.x, Rv.y, clamp(uEA.x, 0.0, 1.0)), Pre), clamp(Wl * 1.5, 0.0, 1.0));
  float M = 0.0;
  if (Rvm > 0.07) { float Thr = 0.16 + 0.6 * grainAt(L); M = smoothstep(Thr - 0.08, Thr + 0.08, Rvm); }
  vec3 C0 = pow(aColor.rgb, vec3(2.2));
  vec3 Fq = max(abs(L - uFB.xyz) - uFH, vec3(0.0)); float Foc = exp(-dot(Fq, Fq) / 260.0), Fw = clamp(uFB.w, 0.0, 1.0);
  float Dl = length(L - uEL.xyz) / max(1.0, uEL.w), Lit = exp(-Dl * Dl * 2.2) * uEH.y;
  float Tw = 0.8 + 0.2 * sin(T * (0.5 + 1.3 * Rnd2) + Rnd * 40.0), Lum = clamp(dot(C0, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
  float Cls = position.w; bool known = Cls > 0.5 && Cls < 31.5;
  float Ed = known ? clamp((Cls - 23.0) / 8.0, 0.0, 1.0) * uEF.y : 0.0;
  float Form = mix(0.6, known ? (Cls > 23.5 ? 0.75 : (Cls - 1.0) / 22.0) : 0.6, uEF.x);
  float D0 = (0.42 + 0.7 * sqrt(Lum)) * (0.12 + 1.45 * Form) * (uEB.x * Tw + Lit * uEB.y);
  float D1 = Ed * (uEB.x * 2.4 + Lit * uEB.y);
  float Full = clamp(uEG.x, 0.0, 1.0), Fd = clamp(Full * uEX.x, 0.0, 1.0);
  vec3 Gc = grade(pow(C0, vec3(max(uEH.w, 0.3))), Full, uEG.w);
  float Ph = fract(Rnd * 13.71 + Rnd2 * 5.37 + sin(dot(floor(L / 6.0), vec3(12.9898, 78.233, 37.719))) * 437.5453);
  vec3 base = Gc * uEB.z * (1.0 + 0.35 * Lit + uEP.w * Full) * mix(1.0, mix(0.45 + 0.9 * Form, 0.18 + 1.6 * Form, Fd), uEF.x);
  float Dh = length(L - uEL.xyz) / mix(75.0, 80.0, Fd);
  float Fall = max(exp(-Dh * Dh * 0.75), 0.62 * Foc * Fw), Flo = mix(0.16, 0.07, Fd);
  float fallAll = mix(1.0, Flo + (1.0 - Flo) * Fall, Full * uEH.y) * mix(1.0, mix(0.14, 1.0, Foc), Fw);
  float Gm = max(Gc.r, max(Gc.g, Gc.b)); vec3 Wt = Gc / (Gm + 0.02);
  float Shine = step(1.0 - uEX.y, Ph) * (0.55 + 0.45 * sin(T * (0.6 + 1.6 * Rnd2) + Rnd * 50.0));
  vec3 shine = mix(Wt, vec3(1.0), 0.12) * (0.12 + 0.88 * clamp(Gm * 1.6, 0.0, 1.0)) * uEX.z * mix(1.0, 0.35, Foc * Fw) * Shine * Fd * mix(1.0, 0.3 + 0.7 * Fall, uEH.y);
  vec3 add = mix(Wt, vec3(1.0), 0.4) * (0.22 + 0.5 * clamp(Gm * 1.5, 0.0, 1.0)) * Ed * (0.5 + 2.3 * Fd) * mix(1.0, 0.25 + 0.75 * Fall, Full * uEH.y) * mix(1.0, mix(0.12, 1.0, Foc), Fw);
  add += vec3(0.002, 0.008, 0.011) * Fd;
  float formAdd = 0.16 * Form * Foc * Fw * Fall;
  add += mix(Wt, vec3(1.0), 0.4) * formAdd;                             // (its grain is left out: 0.5 + Gb averages 1)
  float dustK = 1.0 - mix(0.7, 0.82 - 0.4 * Foc, Fw) * Fd * (1.0 - clamp(uEA.x, 0.0, 1.0));
  float Edge = M * (1.0 - M) * 4.0 * step(0.02, Rvm) * (1.0 - Pre);
  vec3 touch = (mix(Wt, vec3(1.0), 0.25) * (0.1 + 0.9 * sqrt(clamp(Gm, 0.0, 1.0))) * Wl * 0.6 + mix(Wt, vec3(1.0), 0.5) * (0.3 + 0.7 * sqrt(clamp(Gm, 0.0, 1.0))) * Wc * 1.7) * (0.35 + 0.9 * Form + 1.2 * Ed) * uWP.w;
  vA = vec4(base, M); vB = vec4(add, fallAll); vC = vec4(touch, D0 * dustK); vD = vec4(shine, D1 * dustK);
  vG = mix(vec3(1.0), Gc * 3.0, 0.7 * Full) * Edge * uEB.w * (0.5 + 0.5 * Lit);
  // place: dust stirs a little; at the fullest some points flow off the surface
  float Td = T * 0.35 + Rnd * 6.2832;
  vec3 P = L + vec3(sin(Td * 1.3 + Rnd2 * 9.0), cos(Td * 1.1 + Rnd * 7.0), sin(Td * 0.8 + Rnd2 * 3.0)) * uEH.z * (1.0 - M);
  float Hs = fract(Rnd * 5.31 + Rnd2 * 7.13);
  P += (vec3(sin(L.y * 0.045 + T * 0.31) + sin(L.z * 0.11 + T * 0.23), sin(L.z * 0.05 + T * 0.27 + 1.7) + sin(L.x * 0.09 - T * 0.19), sin(L.x * 0.04 - T * 0.21 + 3.1) + 0.8)) * 0.6 * uEX.w * pow(Hs, 9.0) * Fd * M;
  vec4 mv = modelViewMatrix * vec4(P, 1.0); gl_Position = projectionMatrix * mv;
  float cmPx = max(-mv.z * 100.0, 1.0) / uPx;                           // cm one pixel covers at this depth
  float Gs = max(uEP.z, cmPx * 1.3), R = max(mix(uEP.x, uEP.y, M), 0.01) * (1.0 - 0.08 * Fd * M), size = max(2.32 * R / cmPx, 2.0);
  gl_PointSize = min(size, 96.0);
  vE = vec4(R, min(size, 96.0) * cmPx, Gs, Full * 5.0 * (1.0 - 0.75 * Fd)); vF = vec4(Rnd, Rnd2, T, Fd);
}`;

export const POINTS_FS = /* glsl */`${HEAD}
flat in vec4 vA, vB, vC, vD, vE, vF; flat in vec3 vG; out vec4 o;
void main() {
  vec2 Gi = floor((gl_PointCoord - 0.5) * vE.y / vE.z);
  float Gh = fract(sin(dot(Gi, vec2(12.9898, 78.233)) + vF.x * 91.7 + vF.y * 47.3) * 43758.5453), Gb = fract(Gh * 7.13 + vF.y);
  float Rr = length((Gi + 0.5) * vE.z);
  if (Rr > max(vE.x * (0.84 + 0.32 * Gh), vE.z * 0.75)) discard;
  float M = vA.a, Fd = vF.w;
  vec3 col = vec3(mix(0.78, 1.16, Gb) * vC.a + (0.6 + 0.4 * Gb) * vD.a) * (1.0 - M);
  if (M > 0.0) {
    vec3 Real = vA.rgb * mix(mix(0.62, 1.42, Gb * Gb), 0.5 + 1.5 * pow(Gb, 4.0), Fd);
    float Hot = step(0.975, Gb) * (0.5 + 0.5 * sin(vF.z * (1.2 + 3.0 * vF.y) + Gh * 40.0));
    Real = Real / (1.0 + mix(0.35, 1.9, Fd) * dot(Real, vec3(0.2126, 0.7152, 0.0722))) * (1.0 + vE.w * Hot) * vB.a;
    Real += vD.rgb * step(Rr, max(0.5, vE.z * 0.75)) + vB.rgb;
    col += Real * M;
  }
  o = vec4(max(col + vG + vC.rgb * (0.3 + 1.1 * Gb * Gb), vec3(0.0)), 1.0);
}`;

export const BITS_VS = /* glsl */`${HEAD}${REVEAL}${PROJECT}
in vec3 position; in vec3 aOut; in vec3 aColor; in vec2 aSd; uniform vec4 uBB;
flat out vec3 vCol;
void main() {
  gl_Position = vec4(2.0, 2.0, 2.0, 1.0); gl_PointSize = 1.0; vCol = vec3(0.0);
  float Seed = aSd.x, T = uEA.y; vec3 P = position, N = aOut;
  if (fract(Seed * 7.77) > uBB.x * 1.2) return;
  vec2 Rv = revealAt(P); float Wl, Wc; touchLight(P, Wl, Wc);
  float Rvm = max(max(mix(Rv.x, Rv.y, clamp(uEA.x, 0.0, 1.0)), clamp(uEA.z, 0.0, 1.0)), clamp(Wl * 1.5, 0.0, 1.0));
  if (Rvm < 0.35) return;
  float r1 = fract(Seed * 157.31), r2 = fract(Seed * 91.7 + 0.37), r3 = fract(Seed * 33.17 + 0.71);
  float Life = T * mix(0.05, 0.12, r1) + r2 * 7.0, Ph = fract(Life), Cy = floor(Life);
  float h1 = fract(sin(Cy * 12.9898 + Seed * 78.233) * 43758.5453), h2 = fract(sin(Cy * 39.346 + Seed * 11.135) * 24634.6345);
  float h3 = fract(sin(Cy * 73.156 + Seed * 52.235) * 13758.5453), h4 = fract(sin(Cy * 27.619 + Seed * 95.121) * 34761.3221);
  float Rise = (1.0 - (1.0 - Ph) * (1.0 - Ph)) * mix(1.5, uBB.y, aSd.y > 0.5 ? h1 : h1 * h1 * h1);
  vec3 Off = normalize(N + vec3(h2 - 0.5, h3 - 0.5, h4 - 0.4) * 1.5 + vec3(0.0, 0.0, 0.001)) * Rise;
  Off += vec3(sin(Ph * 4.0 + h2 * 6.28), cos(Ph * 3.3 + h3 * 6.28), sin(Ph * 2.7 + h4 * 6.28)) * Rise * 0.2 + vec3(0.0, 0.0, 1.0) * Ph * Rise * 0.25;
  if (aSd.y > 1.5) Off = (uCam - P) * mix(0.12, 0.55, r1) + (vec3(h1, h2, h3) - 0.5) * 80.0 + vec3(sin(T * 0.13 + r2 * 9.0), cos(T * 0.11 + r3 * 9.0), sin(T * 0.09 + r1 * 9.0)) * 12.0;
  float Size = uBB.z * (aSd.y > 1.5 ? mix(0.6, 2.4, r3 * r3) : aSd.y > 0.5 ? mix(0.55, 2.6, r3 * r3 * r3) : mix(0.14, 0.45, r3 * r3));
  Size *= smoothstep(0.0, 0.12, Ph) * (1.0 - smoothstep(0.7, 1.0, Ph)) * smoothstep(0.35, 0.85, Rvm) * clamp((uBB.x * 1.2 - fract(Seed * 7.77)) * 5.0, 0.0, 1.0);
  vec3 Ctr = P + Off, V = Ctr - uCam; float Dc = max(length(V), 0.01);
  Size *= smoothstep(25.0, 60.0, Dc);
  vec3 Fm = uFB.xyz, Fv = normalize(Fm - uCam + vec3(0.0, 0.0, 0.001));   // nothing large in front of the object in the hand
  float along = dot(V, Fv), Side = length(V - Fv * along) / max(1.0, along) * length(Fm - uCam) / clamp(length(uFH) * 0.75, 20.0, 45.0);
  Size *= mix(1.0, aSd.y > 0.5 ? smoothstep(0.75, 1.15, Side) : mix(0.5, 1.0, smoothstep(0.6, 1.1, Side)), clamp(uFB.w, 0.0, 1.0));
  vec4 mv = modelViewMatrix * vec4(Ctr, 1.0); float px = 2.0 * Size * uPx / max(-mv.z * 100.0, 1.0);
  if (px < 0.6) return;
  gl_Position = projectionMatrix * mv; gl_PointSize = clamp(px, 1.0, 160.0);
  float b = fract(Seed * 51.3);
  vCol = grade(pow(aColor, vec3(2.2)), clamp(uEG.x, 0.0, 1.0), uEG.w) * uBB.w * (aSd.y > 1.5 ? mix(0.5, 2.2, b * b) : b > 0.7 ? 2.6 : 0.8) * (0.8 + 0.2 * sin(T * (1.0 + 2.0 * b) + Seed * 60.0));
}`;
export const BITS_FS = /* glsl */`${HEAD}
flat in vec3 vCol; out vec4 o;
void main() { vec2 q = max(abs(gl_PointCoord * 2.0 - 1.0) - 0.72, 0.0); if (length(q) > 0.28) discard; o = vec4(vCol, 1.0); }`;

// motes in the air (kind 0) and on the objects (1), the visitor's light (2)
export const MOTES_VS = /* glsl */`${HEAD}${REVEAL}${PROJECT}
in vec3 position; in vec3 aOut; in vec2 aSd; uniform vec4 uDL, uDH, uDT, uDX; uniform vec3 uLightAt;
flat out float vB; flat out float vKind;
void main() {
  float Seed = aSd.x, Kind = aSd.y, T = uDT.x; vec3 P = Kind > 1.5 ? uLightAt : position, Off = vec3(0.0), ToH = P - uDH.xyz;
  float Dh = length(ToH), Push = uDH.w * clamp(1.0 - Dh / 45.0, 0.0, 1.0); Push *= Push;
  vKind = Kind;
  if (Kind < 1.5) {
    float A = Seed * 43.98, Sp = 0.05 + 0.08 * fract(Seed * 13.7), Amp = Kind < 0.5 ? 22.0 : 1.2;
    Off = vec3(sin(T * Sp * 1.3 + A), cos(T * Sp * 1.1 + A * 1.7), sin(T * Sp * 0.7 + A * 2.3) * 0.6) * Amp;
    vec3 Away = Dh > 0.01 ? ToH / Dh : vec3(0.0, 0.0, 1.0);
    Off += (normalize(aOut + Away * 0.8 + vec3(0.0, 0.0, 0.001)) * (Kind > 0.5 ? 38.0 : 22.0) + vec3(0.0, 0.0, 12.0)) * Push * (0.4 + 0.6 * fract(Seed * 31.3));
  }
  vec4 mv = modelViewMatrix * vec4(P + Off, 1.0); gl_Position = projectionMatrix * mv;
  float Size = Kind > 1.5 ? uDX.x : uDT.y * (0.6 + 0.8 * fract(Seed * 7.3)), px = 2.0 * Size * uPx / max(-mv.z * 100.0, 1.0);
  gl_PointSize = clamp(px, 1.6, 1000.0);
  if (Kind > 1.5) { vB = uDX.y * (0.86 + 0.14 * sin(T * 1.6)) * uDX.w; return; }
  float Wl, Wc; touchLight(P + Off, Wl, Wc);
  float Dl = length(P + Off - uDL.xyz) / max(1.0, uDL.w), Lit = exp(-Dl * Dl * 2.2), Tw = 0.55 + 0.45 * sin(T * (0.6 + 2.0 * fract(Seed * 17.1)) + Seed * 40.0);
  float B = uDT.z * Tw + Lit * uDT.w * (Kind > 0.5 ? 0.55 : 1.0) + (Wl * 0.25 + Wc * 0.9) * uWP.w * (0.4 + 0.6 * Tw);
  B *= (1.0 - 0.85 * Push) * uDX.w * clamp((length(P - uCam) - 40.0) / 70.0, 0.0, 1.0);
  vB = B * min(1.0, px * px / 2.56);                                    // smaller than a pixel: fainter, not larger
}`;
export const MOTES_FS = /* glsl */`${HEAD}
flat in float vB; flat in float vKind; out vec4 o;
void main() {
  vec2 q = gl_PointCoord * 2.0 - 1.0; float R2 = dot(q, q), v;
  if (vKind > 1.5) v = exp(-R2 * 70.0) * 30.0 + exp(-R2 * 16.0) * 3.0 + exp(-R2 * 4.0) * 0.9 * clamp((1.0 - R2) * 3.0, 0.0, 1.0);
  else { v = clamp(1.0 - R2, 0.0, 1.0); v *= v; }
  o = vec4(vec3(v * vB), 1.0);
}`;

// ---------------------------------------------------------------- after the points: depth shade, focus, bloom (three's), film
export const FULL_VS = /* glsl */`${HEAD}
in vec3 position; out vec2 vUv; void main() { vUv = position.xy * 0.5 + 0.5; gl_Position = vec4(position.xy, 0.0, 1.0); }`;
const DEPTH = /* glsl */`uniform sampler2D uDepth; uniform vec2 uNF;
float depthAt(vec2 uv) { float z = textureLod(uDepth, uv, 0.0).r * 2.0 - 1.0; return 2.0 * uNF.x * uNF.y / (uNF.y + uNF.x - z * (uNF.y - uNF.x)); }   // m
`;
// eye-dome lighting: a pixel gets darker the more its neighbours stand in front of it
export const SHADE_FS = /* glsl */`${HEAD}${DEPTH}
uniform sampler2D uCol; uniform vec2 uTexel; uniform vec4 uED; in vec2 vUv; out vec4 o;
void main() {
  vec3 c = textureLod(uCol, vUv, 0.0).rgb; float d0 = depthAt(vUv);
  if (d0 < uNF.y * 0.98) {
    float l0 = log2(d0), s = 0.0;
    for (int i = 0; i < 8; i++) {
      float a = float(i) * 0.785398 + 0.39; vec2 dir = vec2(cos(a), sin(a)) * uTexel * uED.y;
      float e1 = max(0.0, l0 - log2(depthAt(vUv + dir))), e2 = max(0.0, l0 - log2(depthAt(vUv + dir * 3.0)));
      s += min(e1, 0.015) * (1.0 - uED.w * smoothstep(0.02, 0.05, e1)) + min(e2, 0.015) * (1.0 - uED.w * smoothstep(0.02, 0.05, e2));
    }
    c *= exp(-uED.x * s / 16.0);
  }
  o = vec4(c, d0);
}`;
// circle of confusion as Unreal's camera: 36 mm sensor, the lens of the field of view. uCoc = (focus m, k, max front, max back), share of the width
export const COC = /* glsl */`uniform vec4 uCoc; float cocOf(float d) { float c = uCoc.y * (d - uCoc.x) / max(d, 0.05); return clamp(c, -uCoc.z, uCoc.w); }`;
export const HALF_FS = /* glsl */`${HEAD}${COC}
uniform sampler2D uCol; uniform vec2 uTexel; in vec2 vUv; out vec4 o;
void main() {
  vec4 a = textureLod(uCol, vUv + uTexel * vec2(-0.5, -0.5), 0.0), b = textureLod(uCol, vUv + uTexel * vec2(0.5, -0.5), 0.0);
  vec4 c = textureLod(uCol, vUv + uTexel * vec2(-0.5, 0.5), 0.0), d = textureLod(uCol, vUv + uTexel * vec2(0.5, 0.5), 0.0);
  o = vec4((a.rgb + b.rgb + c.rgb + d.rgb) * 0.25, cocOf(min(min(a.a, b.a), min(c.a, d.a))));
}`;
export const BOKEH_FS = /* glsl */`${HEAD}
uniform sampler2D uHalf; uniform float uMax, uAspect, uTaps, uLod; in vec2 vUv; out vec4 o;
void main() {
  vec4 c0 = textureLod(uHalf, vUv, 0.0); float mine = abs(c0.a); vec3 sum = c0.rgb; float w = 1.0, front = 0.0, all = 1.0;
  float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2832;
  int n = int(uTaps);
  for (int i = 0; i < n; i++) {
    float r = sqrt((float(i) + 0.5) / uTaps) * uMax, a = float(i) * 2.39996323 + j; vec2 uv = vUv + vec2(cos(a), sin(a) * uAspect) * r;
    float cs = textureLod(uHalf, uv, 0.0).a, sz = abs(cs);
    if (cs > c0.a) sz = min(sz, mine * 2.0);                            // what lies behind does not spill over what is sharp
    float k = smoothstep(r - uMax * 0.06, r + uMax * 0.06, sz);
    if (k > 0.0) { sum += textureLod(uHalf, uv, min(uLod, 1.0 + sz / uMax * uLod)).rgb * k; w += k; }
    all += 1.0; if (cs < -0.0008) front += smoothstep(r - uMax * 0.1, r + uMax * 0.1, -cs);
  }
  o = vec4(sum / w, clamp(front / all * 3.0, 0.0, 1.0));
}`;
export const FOCUS_FS = /* glsl */`${HEAD}${COC}
uniform sampler2D uCol, uBlur; uniform vec2 uTexel; uniform float uWidth, uOn; in vec2 vUv; out vec4 o;
void main() {
  vec4 c = textureLod(uCol, vUv, 0.0);
  if (uOn > 0.5) {
    vec4 b = vec4(0.0); for (int i = 0; i < 4; i++) b += textureLod(uBlur, vUv + (vec2(i & 1, i >> 1) * 2.0 - 1.0) * uTexel * 1.1, 0.0) * 0.25;
    c.rgb = mix(c.rgb, b.rgb, max(smoothstep(0.6, 2.6, abs(cocOf(c.a)) * uWidth), b.a));
  }
  o = vec4(min(c.rgb, vec3(60.0)), 1.0);
}`;
export const FILM_FS = /* glsl */`${HEAD}
uniform sampler2D uCol; uniform vec4 uFilm; uniform float uAspect, uGain; in vec2 vUv; out vec4 o;      // fringe, vignette, grain, time
vec3 aces(vec3 x) { return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
  vec2 q = vUv - 0.5; vec3 c = textureLod(uCol, vUv, 0.0).rgb;
  if (uFilm.x > 0.01) { vec2 s = q * uFilm.x * 0.006; c.r = textureLod(uCol, vUv - s, 0.0).r; c.b = textureLod(uCol, vUv + s, 0.0).b; }
  vec2 v = q * 2.0 * vec2(1.0, 1.0 / max(1.0, uAspect)) * uFilm.y; float m = 1.0 / (1.0 + dot(v, v)); c *= m * m;
  c = aces(c * uGain); c = mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
  float n = fract(sin(dot(gl_FragCoord.xy + fract(uFilm.w) * 61.0, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
  o = vec4(c + n * uFilm.z * 0.25 * sqrt(max(c, vec3(0.0))) + n / 255.0, 1.0);
}`;
