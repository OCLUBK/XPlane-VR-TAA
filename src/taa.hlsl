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
};
Texture2D<float4> Cur : register(t0);
Texture2D<float>  Dep : register(t1);
Texture2D<float4> Hist : register(t2);   // rgb = resolved colour (sqrt space), a = invZ
SamplerState Lin : register(s0);

float4 VS(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0, 1);
}

float3 toY(float3 c) { return float3(dot(c, float3(.25, .5, .25)), .5 * c.r - .5 * c.b, -.25 * c.r + .5 * c.g - .25 * c.b); }
float3 fromY(float3 y) { float t = y.x - y.z; return float3(t + y.y, y.x + y.z, t - y.y); }

float invZAt(int2 q) {   // q: pixel relative to the eye rectangle
    q = clamp(q, 0, int2(rect.zw) - 1);
    int2 d = int2(depRect.xy + (float2(q) + .5) * depRect.zw / rect.zw);
    return max(depK.x + Dep.Load(int3(d, 0)) * depK.y, 0);
}

float3 histCatmull(float2 pos) {   // pos: texel position in the texture
    float2 c = floor(pos - .5) + .5, f = pos - c;
    float2 w0 = f * (-.5 + f * (1 - .5 * f)), w1 = 1 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (.5 + f * (2 - 1.5 * f)), w3 = f * f * (-.5 + .5 * f), w12 = w1 + w2;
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
float2 toPrev(float3 h) { return (h.xy / -h.z - prevTan.xy) / prevTan.zw; }

// How badly last frame disagrees with this one if the surface moved as h says.
float misfit(float3 h, float iz, float3 mean, float3 sd) {
    if (h.z > -1e-4) return 1e3;
    float2 pu = toPrev(h); if (any(pu < 0) || any(pu > 1)) return 1e3;
    float4 o = Hist.SampleLevel(Lin, (rect.xy + pu * rect.zw) * misc.xy, 0); float e = iz / -h.z;
    return dot(max(abs(toY(o.rgb) - mean) - sd, 0), 1) + .2 * saturate(abs(o.a - e) / max(max(o.a, e), 1e-4));
}

// Small sparse test image: world pixels only, mismatch against last frame. Averaged on the CPU.
float4 PS_Measure(float4 sv : SV_Position) : SV_Target {
    int2 q = int2((float2(sv.x - wprm.w, sv.y) / float2(96, 64) * .8 + .1) * rect.zw);
    float iz = 0; float3 m = 0;
    [unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x) { iz = max(iz, invZAt(q + int2(x, y))); m += sqrt(max(Cur.Load(int3(q + int2(x, y) + int2(rect.xy), 0)).rgb, 0)); }
    if (iz > wprm.y) return 0;
    float3 h = movedW(float3(curTan.xy + (float2(q) + .5) / rect.zw * curTan.zw, -1), iz); if (h.z > -1e-4) return 0;
    float2 pu = toPrev(h); if (any(pu < .01) || any(pu > .99)) return 0;
    float2 p = rect.xy + pu * rect.zw; float3 o = 0;
    [unroll] for (int j = -1; j <= 1; ++j) [unroll] for (int i = -1; i <= 1; ++i) o += Hist.SampleLevel(Lin, (p + float2(i, j)) * misc.xy, 0).rgb;
    return float4(dot(abs(m - o) / 9, float3(.25, .5, .25)), 1, 0, 0);
}

float4 PS_Resolve(float4 sv : SV_Position) : SV_Target {
    int2 q = int2(sv.xy) - int2(rect.xy), mx = int2(rect.zw) - 1;
    float3 c = 0, m1 = 0, m2 = 0; float near = 0;
    [unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x) {
        int2 p = clamp(q + int2(x, y), 0, mx);
        float3 s = toY(sqrt(max(Cur.Load(int3(p + int2(rect.xy), 0)).rgb, 0)));
        m1 += s; m2 += s * s; if (x == 0 && y == 0) c = s;
        near = max(near, invZAt(p));    // nearest surface, so edges move with the object in front
    }
    float own = invZAt(q);
    if (prm.w > .5) return float4(fromY(c), own);

    float2 uv = (float2(q) + .5) / rect.zw;
    float3 dir = float3(curTan.xy + uv * curTan.zw, -1);
    float3 h = movedM(dir, near); bool world = false;
    if (wprm.x > .5 && near < wprm.z) {
        float3 hw = movedW(dir, near); world = near < wprm.y;
        if (!world) {       // could be wing or ground: take whichever movement fits the picture
            float3 mm = m1 / 9, ss = sqrt(max(m2 / 9 - mm * mm, 0)); world = misfit(hw, near, mm, ss) + .01 < misfit(h, near, mm, ss);
        }
        if (world) h = hw;
    }
    if (misc.z > 2.5) return float4(fromY(c) * (world ? float3(.6, 1, .6) : float3(1, .7, .7)), own);   // debug 3
    if (h.z > -1e-4) return float4(fromY(c), own);
    float2 pu = toPrev(h);
    if (misc.z > .5 && misc.z < 1.5) pu = uv;      // debug 1: ignore head motion
    if (any(pu < 0) || any(pu > 1)) return float4(fromY(c), own);

    // Newly uncovered: everything around the old position was clearly closer than this surface.
    float expect = near / -h.z;
    float2 pos = rect.xy + pu * rect.zw;
    float2 g = clamp(pos, rect.xy + 2, rect.xy + rect.zw - 2) * misc.xy;
    float4 a = min(min(Hist.GatherAlpha(Lin, g, int2(-1, -1)), Hist.GatherAlpha(Lin, g, int2(1, -1))),
                   min(Hist.GatherAlpha(Lin, g, int2(-1, 1)), Hist.GatherAlpha(Lin, g, int2(1, 1))));
    bool fresh = min(min(a.x, a.y), min(a.z, a.w)) > expect * 1.3 + .02;
    if (fresh) return misc.z > 1.5 && misc.z < 2.5 ? float4(1, 0, 0, own) : float4(fromY(c), own);

    m1 /= 9; m2 /= 9;
    float3 sd = sqrt(max(m2 - m1 * m1, 0)) * prm.y + 1e-4;
    float3 hc = toY(histCatmull(pos)), d = hc - m1;
    float3 u = abs(d / sd); float k = max(u.x, max(u.y, u.z));
    if (k > 1) hc = m1 + d / k;
    // Resampling history softens it a little every frame, so lean on it less while the image moves.
    float a2 = lerp(prm.x, max(prm.x, misc.w), saturate(length(pos - sv.xy) / .75));
    return float4(max(fromY(lerp(hc, c, a2)), 0), own);
}

float4 PS_Sharpen(float4 sv : SV_Position) : SV_Target {
    int2 lo = int2(rect.xy), hi = int2(rect.xy + rect.zw) - 1, p = int2(sv.xy);
    float3 c = Hist.Load(int3(p, 0)).rgb;
    float3 n = Hist.Load(int3(clamp(p + int2(0, -1), lo, hi), 0)).rgb, s = Hist.Load(int3(clamp(p + int2(0, 1), lo, hi), 0)).rgb;
    float3 w = Hist.Load(int3(clamp(p + int2(-1, 0), lo, hi), 0)).rgb, e = Hist.Load(int3(clamp(p + int2(1, 0), lo, hi), 0)).rgb;
    float3 mn = min(c, min(min(n, s), min(w, e))), mxx = max(c, max(max(n, s), max(w, e)));
    float3 k = -sqrt(saturate(min(mn, 1 - mxx) / max(mxx, 1e-3))) * .2 * prm.z;
    float3 o = clamp((c + (n + s + w + e) * k) / (1 + 4 * k), mn, mxx);
    return float4(o * o, 1);
}
