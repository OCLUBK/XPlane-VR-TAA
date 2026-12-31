// Temporal resolve + sharpen for one eye. Work space is sqrt(linear), YCoCg for clipping.
cbuffer CB : register(b0) {
    float4 M0, M1, M2;   // prevDir = M.xyz * dir + M.w * invZ   (camera motion between frames)
    float4 curTan;       // left, top, width, height in tangent units, unshifted view
    float4 prevTan;
    float4 rect;         // this eye's rectangle in the colour texture: x, y, w, h
    float4 depRect;      // same for depth
    float4 depK;         // invZ = x + depth * y
    float4 prm;          // blend weight, clip width, sharpness, 1 = no history
    float4 misc;         // 1/texW, 1/texH, debug mode, blend weight while moving
    float4 W0, W1, W2;   // same as M, for the world outside a moving aircraft
    float4 wprm;         // 1 = use W, 1/far: beyond is world, 1/near: closer is aircraft, tile x (measuring)
    float4 gnd;          // dot(xyz, dir) = invZ of level ground below, w: 1 = look for scenery behind see-through parts
    float4 jit;          // xy = where in the pixel this frame was sampled, pixels from the centre, z: 1 = keep fine detail (0 = as in 1.2), w: sharpness outside (prm.z = cockpit)
    float4 pic;          // brightness, contrast, shadows, highlights: -1..1 or 0..1
    float4 pic2;         // vibrance, 1 = any of the five is used, frame number for the dither, 1 = show the cockpit/outside split in colours
    float4 X0, X1, X2;   // outside views: same as M, for the aircraft
    float4 acf;          // outside views: the aircraft's place, eye axes, and size in metres; size 0 = cockpit view
    float4 picB;         // the picture outside: as pic
    float4 picB2;        // its vibrance, 1 = it differs from the cockpit's, 2 = and Area below has the border
};
Texture2D<float4> Cur : register(t0);
Texture2D<float>  Dep : register(t1);
Texture2D<float4> Hist : register(t2);   // rgb = resolved colour (sqrt space), a = invZ
Texture2D<float4> Mark : register(t3);   // debug colours: only for the picture shown, never in the history
Texture2D<float> Area : register(t4);    // share of cockpit in each pixel, smoothed over time like the picture. Only while the two pictures differ.
SamplerState Lin : register(s0);

float4 VS(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0, 1);
}

// The part of the image the lenses can show, as triangles. Outside it nothing is drawn, and the history keeps a = NEVER.
#define NEVER 60000
StructuredBuffer<float2> Tri : register(t0);
float4 VS_Mask(uint id : SV_VertexID) : SV_Position { return float4(Tri[id], 0, 1); }

float3 toY(float3 c) { return float3(dot(c, float3(.25, .5, .25)), .5 * c.r - .5 * c.b, -.25 * c.r + .5 * c.g - .25 * c.b); }
float3 fromY(float3 y) { float t = y.x - y.z; return float3(t + y.y, y.x + y.z, t - y.y); }

// 1 = cockpit, 0 = outside, by distance: all cockpit up to 2.5 m, all outside from 6 m.
float inside(float iz) { return saturate((iz - 1. / 6) / (1. / 2.5 - 1. / 6)); }

float invZAt(int2 q) {   // q: pixel relative to the eye rectangle
    q = clamp(q, 0, int2(rect.zw) - 1);
    int2 d = int2(depRect.xy + (float2(q) + .5) * depRect.zw / rect.zw);
    return max(depK.x + Dep.Load(int3(d, 0)) * depK.y, 0);
}

float3 histCatmull(float2 pos) {   // pos: texel position in the texture
    float2 c = floor(pos - .5) + .5, f = pos - c;
    float A = jit.z > .5 ? -.6 : -.5;      // cubic filter: -.5 = Catmull-Rom, a little lower is sharper
    float2 f2 = f * f, f3 = f2 * f, w0 = A * (f3 - 2 * f2 + f), w1 = (A + 2) * f3 - (A + 3) * f2 + 1;
    float2 w3 = A * (f2 - f3), w2 = 1 - w0 - w1 - w3, w12 = w1 + w2;
    float2 lo = rect.xy + .5, hi = rect.xy + rect.zw - .5;
    float2 t0 = clamp(c - 1, lo, hi) * misc.xy, t3 = clamp(c + 2, lo, hi) * misc.xy, t12 = clamp(c + w2 / w12, lo, hi) * misc.xy;
    float3 r = Hist.SampleLevel(Lin, float2(t12.x, t0.y), 0).rgb * w12.x * w0.y
             + Hist.SampleLevel(Lin, float2(t0.x, t12.y), 0).rgb * w0.x * w12.y
             + Hist.SampleLevel(Lin, t12, 0).rgb * w12.x * w12.y
             + Hist.SampleLevel(Lin, float2(t3.x, t12.y), 0).rgb * w3.x * w12.y
             + Hist.SampleLevel(Lin, float2(t12.x, t3.y), 0).rgb * w12.x * w3.y;
    float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(r / w, 0);
}

float3 movedM(float3 dir, float iz) { return float3(dot(M0.xyz, dir), dot(M1.xyz, dir), dot(M2.xyz, dir)) + float3(M0.w, M1.w, M2.w) * iz; }
float3 movedW(float3 dir, float iz) { return float3(dot(W0.xyz, dir), dot(W1.xyz, dir), dot(W2.xyz, dir)) + float3(W0.w, W1.w, W2.w) * iz; }
float3 movedX(float3 dir, float iz) { return float3(dot(X0.xyz, dir), dot(X1.xyz, dir), dot(X2.xyz, dir)) + float3(X0.w, X1.w, X2.w) * iz; }
bool atAircraft(float3 dir, float iz, float size) { return length(dir / max(iz, 1e-5) - acf.xyz) < size; }
float2 toPrev(float3 h) { return (h.xy / -h.z - prevTan.xy) / prevTan.zw; }

// How badly last frame disagrees with this one if the surface moved as h says.
float misfit(float3 h, float iz, float3 mean, float3 sd) {
    if (h.z > -1e-4) return 1e3;
    float2 pu = toPrev(h); if (any(pu < 0) || any(pu > 1)) return 1e3;
    float4 o = Hist.SampleLevel(Lin, (rect.xy + pu * rect.zw) * misc.xy, 0); float e = iz / -h.z;
    return dot(max(abs(toY(o.rgb) - mean) - sd, 0), 1) + .2 * saturate(abs(o.a - e) / max(max(o.a, e), 1e-4));
}

// Mean difference between this frame's patch (9 samples, STEP apart) and last frame's picture around prev position pu.
#ifndef STEP
#define STEP 1
#define KEEP .8
#define FLOOR .003
#endif
float patchDiff(float3 cur[9], float2 pu) {
    float2 p = rect.xy + pu * rect.zw + jit.xy, lo = rect.xy + .5, hi = rect.xy + rect.zw - .5; float s = 0;
    [unroll] for (int i = 0; i < 9; ++i) { float3 o = toY(Hist.SampleLevel(Lin, clamp(p + float2(i % 3 - 1, i / 3 - 1) * STEP, lo, hi) * misc.xy, 0).rgb); s += dot(abs(cur[i] - o), float3(1, .5, .5)); }
    return s / 9;
}

// Small sparse test image: world pixels only, mismatch against last frame. Averaged on the CPU.
float4 PS_Measure(float4 sv : SV_Position) : SV_Target {
    int2 q = int2((float2(sv.x - wprm.w, sv.y) / float2(96, 64) * .8 + .1) * rect.zw);
    float iz = 0; float3 m = 0;
    [unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x) { iz = max(iz, invZAt(q + int2(x, y))); m += sqrt(max(Cur.Load(int3(q + int2(x, y) + int2(rect.xy), 0)).rgb, 0)); }
    float3 dir = float3(curTan.xy + (float2(q) + .5) / rect.zw * curTan.zw, -1);
    if (acf.w > 0 ? iz > 1. / 8 || atAircraft(dir, iz, acf.w * 1.2) : iz > wprm.y) return 0;
    float3 h = movedW(dir, iz); if (h.z > -1e-4) return 0;
    float2 pu = toPrev(h); if (any(pu < .01) || any(pu > .99)) return 0;
    float2 p = rect.xy + pu * rect.zw; float4 o = 0;
    [unroll] for (int j = -1; j <= 1; ++j) [unroll] for (int i = -1; i <= 1; ++i) o += Hist.SampleLevel(Lin, (p + float2(i, j)) * misc.xy, 0);
    if (o.a > NEVER / 50) return 0;       // touches the part that is never drawn
    return float4(dot(abs(m - o.rgb) / 9, float3(.25, .5, .25)), 1, 0, 0);
}

// Built twice: with AREA it also keeps the border between cockpit and outside, for separate pictures.
float4 PS_Resolve(float4 sv : SV_Position, out float4 mark : SV_Target1
#ifdef AREA
    , out float area : SV_Target2
#endif
    ) : SV_Target0 {
    mark = 1;
    int2 q = int2(sv.xy) - int2(rect.xy), mx = int2(rect.zw) - 1;
    float3 c = 0, m1 = 0, m2 = 0; float near = 0;
    [unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x) {
        int2 p = clamp(q + int2(x, y), 0, mx);
        float3 s = toY(sqrt(max(Cur.Load(int3(p + int2(rect.xy), 0)).rgb, 0)));
        m1 += s; m2 += s * s; if (x == 0 && y == 0) c = s;
        near = max(near, invZAt(p));    // nearest surface, so edges move with the object in front
    }
    float own = invZAt(q);
#ifdef AREA
    area = inside(own);
#endif
    if (prm.w > .5) return float4(fromY(c), own);

    float2 uv = (float2(q) + .5) / rect.zw;
    float3 dir = float3(curTan.xy + uv * curTan.zw, -1);
    float3 h = movedM(dir, near); bool world = false;
    bool plane = false;
    [branch] if (acf.w > 0) {       // outside view: scenery, the aircraft, and X-Plane's own windows floating near you all move differently
        float3 hw = movedW(dir, near); plane = atAircraft(dir, near, acf.w); bool close = near > 1. / 8;
        if (!plane && !close) { h = hw; world = true; }
        else {
            float3 mm = m1 / 9, ss = sqrt(max(m2 / 9 - mm * mm, 0)), hx = movedX(dir, near);
            float bx = plane ? misfit(hx, near, mm, ss) : 1e3, bm = misfit(h, near, mm, ss) + (plane ? .01 : 0), bw = misfit(hw, near, mm, ss) + .01;
            if (bw < min(bx, bm)) { h = hw; world = true; } else if (bx <= bm) h = hx;
        }
    }
    else if (wprm.x > .5 && near < wprm.z) {
        float3 hw = movedW(dir, near); world = near < wprm.y;
        if (!world) {       // could be wing or ground: take whichever movement fits the picture
            float3 mm = m1 / 9, ss = sqrt(max(m2 / 9 - mm * mm, 0)); world = misfit(hw, near, mm, ss) + .01 < misfit(h, near, mm, ss);
        }
        if (world) h = hw;
    }
    // A spinning rotor disc or a window can write its own depth. Then the picture shows scenery, but the depth says it is a few
    // metres away or less. Try the movement of far scenery and of the ground below, and take it only if it clearly fits better.
    bool glass = false;
    if (gnd.w > .5 && !world && (acf.w > 0 ? plane : near >= wprm.y)) {
        float2 p0 = toPrev(h); bool ok0 = h.z < -1e-4 && all(p0 >= 0) && all(p0 <= 1);
        float g = max(dot(gnd.xyz, dir), 0), c0 = -1, best = 1e3; float3 hb = h, nine[9]; [unroll] for (int n = 0; n < 9; ++n) nine[n] = 0;
        [loop] for (int k = 0; k < 3; ++k) {
            if (k > 0 && g < 1e-6) break;
            float iz = min(g * (k == 0 ? 0 : k == 1 ? 1 : 1.7), near); float3 hf = wprm.x > .5 ? movedW(dir, iz) : movedM(dir, iz);
            float2 pf = toPrev(hf); if (hf.z > -1e-4 || any(pf < 0) || any(pf > 1)) continue;
            if (ok0 && length((pf - p0) * rect.zw) < .25) continue;      // same place: nothing to choose
            if (c0 < 0) {
                [unroll] for (int j = 0; j < 9; ++j) nine[j] = toY(sqrt(max(Cur.Load(int3(clamp(q + int2(j % 3 - 1, j / 3 - 1) * STEP, 0, mx) + int2(rect.xy), 0)).rgb, 0)));
                c0 = ok0 ? patchDiff(nine, p0) : 1e3;
            }
            float v = patchDiff(nine, pf); if (v < best) { best = v; hb = hf; }
        }
        if (best < KEEP * c0 - FLOOR) { h = hb; glass = true; }
    }
    if (misc.z > 2.5) mark = float4(glass ? float3(.4, .6, 1) : world ? float3(.6, 1, .6) : float3(1, .7, .7), 1);   // debug 3
    if (h.z > -1e-4) return float4(fromY(c), own);
    float2 pu = toPrev(h);
    if (misc.z > .5 && misc.z < 1.5) pu = uv;      // debug 1: ignore head motion
    if (any(pu < 0) || any(pu > 1)) return float4(fromY(c), own);

    // Newly uncovered: everything around the old position was clearly closer than this surface.
    float expect = glass ? near : near / -h.z;    // the glass itself stays where it was
    float2 pos = rect.xy + pu * rect.zw;
    float2 g = clamp(pos, rect.xy + 2, rect.xy + rect.zw - 2) * misc.xy;
    float4 a = min(min(Hist.GatherAlpha(Lin, g, int2(-1, -1)), Hist.GatherAlpha(Lin, g, int2(1, -1))),
                   min(Hist.GatherAlpha(Lin, g, int2(-1, 1)), Hist.GatherAlpha(Lin, g, int2(1, 1))));
    bool fresh = min(min(a.x, a.y), min(a.z, a.w)) > expect * 1.3 + .02;
    if (fresh) { if (misc.z > 1.5 && misc.z < 2.5) mark = float4(1, 0, 0, 1); return float4(fromY(c), own); }

    m1 /= 9; m2 /= 9;
    float mv = saturate(length(pos - sv.xy) / .75); bool fine = jit.z > .5;
    float3 sd = sqrt(max(m2 - m1 * m1, 0)) * prm.y + 1e-4;
    if (fine) sd *= lerp(1, .65, mv);       // tighter while moving: shorter trails
    float3 hc = toY(histCatmull(pos)), d = hc - m1;
    float3 u = abs(d / sd); float k = max(u.x, max(u.y, u.z));
    if (k > 1) {
        float3 full = hc; hc = m1 + d / k;
        // Thinner than a pixel: this frame can miss a wire completely, and clipping would then erase it. Keep it if history shows
        // a thin line here and both sides of it still match this frame. The trail of something that moved is wide, so it fails.
        [branch] if (fine && abs(full.x - hc.x) > .01) {
            static const float2 dirs[4] = {float2(1.5, 0), float2(0, 1.5), float2(1.06, 1.06), float2(1.06, -1.06)}; float keep = 0;
            [unroll] for (int i = 0; i < 4; ++i) {
                float s0 = toY(Hist.SampleLevel(Lin, (pos + dirs[i]) * misc.xy, 0).rgb).x, s1 = toY(Hist.SampleLevel(Lin, (pos - dirs[i]) * misc.xy, 0).rgb).x;
                float d0 = full.x - s0, d1 = full.x - s1, r = d0 * d1 > 0 ? min(abs(d0), abs(d1)) : 0, off = max(max(abs(s0 - m1.x), abs(s1 - m1.x)) - sd.x, 0);
                keep = max(keep, saturate(1.5 - 3 * off / (r + 1e-3)) * saturate(r * 50));
            }
            hc = lerp(hc, full, keep);
        }
    }
    // Resampling history softens it a little every frame, so lean on it less while the image moves.
    float a2 = lerp(prm.x, max(prm.x, misc.w), mv);
    if (fine) a2 = min(a2 * 1.4 * exp(-2.2 * dot(jit.xy, jit.xy)), 1);     // a frame sampled near the pixel centre says more about this pixel
#ifdef AREA
    float far = near; [unroll] for (int v = -1; v <= 1; ++v) [unroll] for (int w = -1; w <= 1; ++w) far = min(far, invZAt(q + int2(w, v)));
    area = lerp(clamp(Area.SampleLevel(Lin, clamp(pos, rect.xy + .5, rect.xy + rect.zw - .5) * misc.xy, 0), inside(far), inside(near)), area, a2);      // never cockpit where none is near, so nothing trails
#endif
    return float4(max(fromY(lerp(hc, c, a2)), 0), own);
}

// Picture controls. c is sqrt(linear), so 0.5 is about the middle of what the eye sees. Brightness is changed as a whole and the
// colour scaled along, so hues stay put. Every curve only rises: no setting can turn light and dark around.
float3 picture(float3 c, float2 at, float4 pic, float vib) {
    float l0 = dot(c, float3(.25, .6, .15)), l = l0, b = pic.x;
    l = b >= 0 ? l * (1 + 1.5 * b) / (1 + 1.5 * b * l) : l / (1 - 1.5 * b * (1 - l));
    l += pic.y * (l * l * (3 - 2 * l) - l);
    float d = 1 - l; l += 2 * pic.z * l * d * d * d;
    l -= .3 * pic.w * l * l * l;
    c *= l / max(l0, 1e-4);
    float mx = max(c.r, max(c.g, c.b)), sat = mx - min(c.r, min(c.g, c.b)), v = vib;
    c = l + (c - l) * (v >= 0 ? 1 + v * (1 - saturate(sat)) : 1 + v * (1 - .5 * saturate(sat)));
    mx = max(c.r, max(c.g, c.b)); if (mx > 1) c = l + (c - l) * (1 - l) / max(mx - l, 1e-4);      // too bright for the display: paler, not another hue
    float n = frac(52.9829189 * frac(dot(at + 5.588238 * pic2.z, float2(.06711056, .00583715)))) - .5;       // hides steps in dark skies
    return saturate(c + n / 255);
}


float4 PS_Sharpen(float4 sv : SV_Position) : SV_Target {
    int2 lo = int2(rect.xy), hi = int2(rect.xy + rect.zw) - 1, p = int2(sv.xy);
    float4 c4 = Hist.Load(int3(p, 0)), n4 = Hist.Load(int3(clamp(p + int2(0, -1), lo, hi), 0)), s4 = Hist.Load(int3(clamp(p + int2(0, 1), lo, hi), 0));
    float4 w4 = Hist.Load(int3(clamp(p + int2(-1, 0), lo, hi), 0)), e4 = Hist.Load(int3(clamp(p + int2(1, 0), lo, hi), 0));
    float3 c = c4.rgb, n = n4.rgb, s = s4.rgb, w = w4.rgb, e = e4.rgb;
    float3 mn = min(c, min(min(n, s), min(w, e))), mxx = max(c, max(max(n, s), max(w, e)));
    float sharp = prm.z, t = 1;
    float m = 1;
    [branch] if (jit.w != prm.z || pic2.w > .5 || picB2.y > .5) {
        // The depth of an edge moves by a pixel from frame to frame. So for sharpness cockpit means: everything within two pixels is. The change
        // then falls inside the window frame, where there is little to sharpen, and not on its edge, where it would flicker.
        float2 a = rect.xy + 1, b = rect.xy + rect.zw - 1, q = float2(p);      // the four corner blocks, 2 x 2 pixels each
        float4 z[6] = {float4(n4.a, s4.a, w4.a, e4.a), float4(Hist.Load(int3(clamp(p + int2(0, -2), lo, hi), 0)).a, Hist.Load(int3(clamp(p + int2(0, 2), lo, hi), 0)).a,
            Hist.Load(int3(clamp(p + int2(-2, 0), lo, hi), 0)).a, Hist.Load(int3(clamp(p + int2(2, 0), lo, hi), 0)).a),
            Hist.GatherAlpha(Lin, clamp(q - 1, a, b) * misc.xy), Hist.GatherAlpha(Lin, clamp(q + 2, a, b) * misc.xy),
            Hist.GatherAlpha(Lin, clamp(q + float2(2, -1), a, b) * misc.xy), Hist.GatherAlpha(Lin, clamp(q + float2(-1, 2), a, b) * misc.xy)};
        // Colours: the share of cockpit in these 25 pixels, a soft step without an outline. Pixels the lenses never show don't count.
        t = inside(c4.a); float sum = t, cnt = 1;
        [unroll] for (int i = 0; i < 6; ++i) { float4 g = saturate((z[i] - 1. / 6) / (1. / 2.5 - 1. / 6)), u = z[i] < NEVER / 2; t = min(t, min(min(g.x, g.y), min(g.z, g.w))); sum += dot(g, u); cnt += dot(u, 1); }
        m = picB2.y > 1.5 ? Area.Load(int3(p, 0)) : sum / cnt; sharp = lerp(jit.w, prm.z, t);
    }
    float3 k = -sqrt(saturate(min(mn, 1 - mxx) / max(mxx, 1e-3))) * .2 * sharp;
    float3 o = clamp((c + (n + s + w + e) * k) / (1 + 4 * k), mn, mxx);
    if (pic2.y > .5) { float3 i = o; o = picture(i, sv.xy, pic, pic2.x); [branch] if (picB2.y > .5) o = lerp(picture(i, sv.xy, picB, picB2.x), o, m); }
    if (pic2.w > .5) o *= lerp(float3(.45, .7, 1), float3(1, .7, .35), picB2.y > .5 ? m : t);      // debug 5
    if (misc.z > 1.5) { float3 k3 = Mark.Load(int3(p, 0)).rgb; o = misc.z > 2.5 ? o * k3 : all(k3 == float3(1, 0, 0)) ? k3 : o; }
    return float4(o * o, 1);
}
