// How the outside world moved between two frames, seen from the headset's space.
//
// X-Plane gives the aircraft (A) and camera (V) in world coordinates; OpenXR gives
// the head (H) in headset space. V = A * S * H, where S (seat: headset space ->
// aircraft) is constant until the view is recentred. S is averaged from recent
// frames; whether the camera values include the head, and how many frames they lag,
// is worked out from which combination gives a constant S.
#pragma once
#include "share.h"
#include <openxr/openxr.h>
#include <cmath>
#include <cstring>
#include <deque>

struct Rt { double R[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, t[3] = {0, 0, 0}; };
inline Rt mul(const Rt& a, const Rt& b) {
    Rt o; for (int i = 0; i < 3; ++i) { o.t[i] = a.t[i]; for (int j = 0; j < 3; ++j) { o.t[i] += a.R[i][j] * b.t[j]; o.R[i][j] = 0; for (int k = 0; k < 3; ++k) o.R[i][j] += a.R[i][k] * b.R[k][j]; } } return o;
}
inline Rt inv(const Rt& a) { Rt o; for (int i = 0; i < 3; ++i) { o.t[i] = 0; for (int j = 0; j < 3; ++j) { o.R[i][j] = a.R[j][i]; o.t[i] -= a.R[j][i] * a.t[j]; } } return o; }
// Heading clockwise from north (-z), pitch up, roll right; x east, y up, z south.
inline Rt fromEuler(double psi, double theta, double phi, double x, double y, double z) {
    const double d = 3.14159265358979323846 / 180; double a = -psi * d, b = theta * d, c = -phi * d; Rt Y, X, Z;
    Y.R[0][0] = cos(a); Y.R[0][2] = sin(a); Y.R[2][0] = -sin(a); Y.R[2][2] = cos(a);
    X.R[1][1] = cos(b); X.R[1][2] = -sin(b); X.R[2][1] = sin(b); X.R[2][2] = cos(b);
    Z.R[0][0] = cos(c); Z.R[0][1] = -sin(c); Z.R[1][0] = sin(c); Z.R[1][1] = cos(c);
    Rt o = mul(mul(Y, X), Z); o.t[0] = x; o.t[1] = y; o.t[2] = z; return o;
}
inline Rt fromQuat(double x, double y, double z, double w, double px, double py, double pz) {
    double n = sqrt(x * x + y * y + z * z + w * w); if (n > 0) { x /= n; y /= n; z /= n; w /= n; } Rt o;
    o.R[0][0] = 1 - 2 * (y * y + z * z); o.R[0][1] = 2 * (x * y - z * w); o.R[0][2] = 2 * (x * z + y * w);
    o.R[1][0] = 2 * (x * y + z * w); o.R[1][1] = 1 - 2 * (x * x + z * z); o.R[1][2] = 2 * (y * z - x * w);
    o.R[2][0] = 2 * (x * z - y * w); o.R[2][1] = 2 * (y * z + x * w); o.R[2][2] = 1 - 2 * (x * x + y * y);
    o.t[0] = px; o.t[1] = py; o.t[2] = pz; return o;
}
inline Rt headOf(const XrPosef& a, const XrPosef& b) {   // midpoint of the two (possibly canted) eyes
    const XrQuaternionf &p = a.orientation, &q = b.orientation; double s = p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w < 0 ? -1 : 1;
    return fromQuat(p.x + s * q.x, p.y + s * q.y, p.z + s * q.z, p.w + s * q.w, (a.position.x + b.position.x) / 2., (a.position.y + b.position.y) / 2., (a.position.z + b.position.z) / 2.);
}
inline double angleBetween(const Rt& a, const Rt& b) {   // small-angle safe
    double s = 0; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { double d = a.R[i][j] - b.R[i][j]; s += d * d; } return sqrt(s / 2);
}

struct World {
    enum { kCombos = 12, kWindow = 45, kLags = 3 };
    TaaShare* sh = nullptr; Rt S; bool haveS = false, havePos = false; int combo = 2; double resRot = 0, resPos = 0;
    struct Row { Rt T[kCombos]; }; std::deque<Row> rows;
    Rt lastHead; LONG64 lastSeq = -1;                       // previous frame, calibrated one frame late
    Rt prevA[kLags]; bool prevOk[kLags]{}; float radius = 10; bool external = false;
    // which sample matches the picture, judged by the picture itself: 0..2 = one older / newest / one newer than at xrLocateViews
    double score[kLags + 1]{}; int measured = 0; int lag = 1; bool trusted = true;

    void reset() { for (auto& p : prevOk) p = false; lastSeq = -1; }
    void restart() { TaaShare* k = sh; *this = World(); sh = k; }
    LONG64 count() const { return sh ? sh->count : 0; }
    bool get(LONG64 i, TaaSample& s) const { LONG64 n = count(); if (i < 0 || i >= n || i < n - 60) return false; s = sh->ring[i % 64]; return true; }
    static Rt acf(const TaaSample& s) { return fromEuler(s.psi, s.theta, s.phi, s.pos[0], s.pos[1], s.pos[2]); }

    // combo = (camera sample offset 0..2) * 4 + (aircraft one sample older ? 2 : 0) + (camera excludes head ? 1 : 0)
    void calibrate() {
        if (lastSeq < 0) return;
        Row r; Rt hi = inv(lastHead); TaaSample s[4];
        for (int i = 0; i < 4; ++i) if (!get(lastSeq - 3 + i, s[i])) return;
        for (int o = 0; o < 3; ++o) for (int k = 0; k < 2; ++k) {
            const TaaSample& c = s[o + 1]; Rt V = fromEuler(c.camPsi, c.camTheta, c.camPhi, c.cam[0], c.cam[1], c.cam[2]);
            Rt B = mul(inv(acf(s[o + 1 - k])), V); r.T[o * 4 + k * 2 + 1] = B; r.T[o * 4 + k * 2] = mul(B, hi);
        }
        rows.push_back(r); if (rows.size() > kWindow) rows.pop_front(); if (rows.size() < 10) return;
        double rr[kCombos], rp[kCombos]; Rt m[kCombos];
        for (int c = 0; c < kCombos; ++c) {
            Rt a; memset(&a, 0, sizeof a);
            for (auto& w : rows) for (int i = 0; i < 3; ++i) { a.t[i] += w.T[c].t[i] / rows.size(); for (int j = 0; j < 3; ++j) a.R[i][j] += w.T[c].R[i][j]; }
            double n = sqrt(a.R[0][0] * a.R[0][0] + a.R[1][0] * a.R[1][0] + a.R[2][0] * a.R[2][0]) + 1e-12; for (int i = 0; i < 3; ++i) a.R[i][0] /= n;
            double d = a.R[0][0] * a.R[0][1] + a.R[1][0] * a.R[1][1] + a.R[2][0] * a.R[2][1]; for (int i = 0; i < 3; ++i) a.R[i][1] -= d * a.R[i][0];
            n = sqrt(a.R[0][1] * a.R[0][1] + a.R[1][1] * a.R[1][1] + a.R[2][1] * a.R[2][1]) + 1e-12; for (int i = 0; i < 3; ++i) a.R[i][1] /= n;
            for (int i = 0; i < 3; ++i) { int p = (i + 1) % 3, q = (i + 2) % 3; a.R[i][2] = a.R[p][0] * a.R[q][1] - a.R[q][0] * a.R[p][1]; }
            rr[c] = rp[c] = 0; for (auto& w : rows) { double e = angleBetween(w.T[c], a); rr[c] += e * e; for (int i = 0; i < 3; ++i) { double g = w.T[c].t[i] - a.t[i]; rp[c] += g * g; } }
            rr[c] = sqrt(rr[c] / rows.size()); rp[c] = sqrt(rp[c] / rows.size()); m[c] = a;
        }
        auto cost = [&](int c) { return rr[c] + .1 * rp[c]; };
        int b = combo; for (int c = 0; c < kCombos; ++c) if (cost(c) < cost(b)) b = c;
        if (cost(combo) > .003 && cost(b) < .6 * cost(combo)) combo = b;
        resRot = rr[combo]; resPos = rp[combo];
        if (resRot < .02) {
            for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) S.R[i][j] = m[combo].R[i][j]; haveS = true;
            if (resPos < .15 || !havePos) { for (int i = 0; i < 3; ++i) S.t[i] = m[combo].t[i]; havePos |= resPos < .15; }
        }
    }

    // D[c]: static world point, headset space now -> headset space last frame.
    void frame(const XrPosef& l, const XrPosef& r, LONG64 seq, Rt D[kLags], bool ok[kLags]) {
        for (int c = 0; c < kLags; ++c) ok[c] = false;
        if (!sh || !count()) return;
        calibrate(); lastHead = headOf(l, r); lastSeq = seq;
        TaaSample s; if (!get(seq - 1, s)) { reset(); return; }
        radius = s.radius; if ((s.external != 0) != external) { external = s.external != 0; rows.clear(); reset(); lastSeq = -1; }
        double sp = sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2]);
        for (int c = 0; c < kLags; ++c) {
            if (!get(seq - 2 + c, s)) { prevOk[c] = false; continue; }
            Rt A = acf(s); double d = 0; for (int i = 0; i < 3; ++i) d += (A.t[i] - prevA[c].t[i]) * (A.t[i] - prevA[c].t[i]);
            if (prevOk[c] && haveS && !external && sqrt(d) < 3 + .6 * sp) { D[c] = mul(inv(S), mul(mul(inv(prevA[c]), A), S)); ok[c] = true; }   // larger = moved by the sim, not flown
            prevA[c] = A; prevOk[c] = true;
        }
    }
    // Level ground below, seen from the headset: 1/distance along a direction d (headset axes) is dot(g, d). Zero = unknown.
    void ground(float g[3]) const {
        g[0] = g[1] = g[2] = 0; TaaSample s; if (!haveS || external || !prevOk[lag] || !get(count() - 1, s) || s.agl < 0) return;
        double h = s.cam[1] - s.pos[1] + s.agl; if (h < .5) h = .5; Rt E = mul(prevA[lag], S);
        for (int i = 0; i < 3; ++i) g[i] = (float)(-E.R[1][i] / h);
    }
    static bool moving(const Rt& d) { return angleBetween(d, Rt()) + sqrt(d.t[0] * d.t[0] + d.t[1] * d.t[1] + d.t[2] * d.t[2]) / 60 > 5e-4; }
    void judge(const double v[kLags + 1]) {      // v: picture mismatch per timing, last = no world motion
        double k = measured < 20 ? 1. / (measured + 1) : .05; for (int i = 0; i <= kLags; ++i) score[i] += (v[i] - score[i]) * k; ++measured;
        if (measured < 12) return;
        int b = lag; for (int i = 0; i < kLags; ++i) if (score[i] < score[b]) b = i;
        if (score[b] < .95 * score[lag]) lag = b;
        trusted = score[lag] < score[kLags] * (trusted ? 1.02 : .98);
    }
};
