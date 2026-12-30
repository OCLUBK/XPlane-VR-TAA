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

// Outside views. The headset's space is then a camera rig B that moves by itself: V = B * H. X-Plane reports the camera of a
// frame only after that frame has been sent, so B has to be predicted. Several simple guesses run side by side, each is
// compared with the real camera one frame later, and the one with the smallest recent error is used.
struct Rig {
    enum { kGuess = 7 };
    Rt B1, B2, A1, A2, guess[kGuess]; int have = 0; bool open = false; Rt H, A; LONG64 cam = 0; double err[kGuess]{}; int best = 2, seen = 0; double last = 0;
    static Rt level(const Rt& a) { double y = atan2(a.R[0][2], a.R[2][2]); Rt o; o.R[0][0] = cos(y); o.R[0][2] = sin(y); o.R[2][0] = -sin(y); o.R[2][2] = cos(y); for (int i = 0; i < 3; ++i) o.t[i] = a.t[i]; return o; }
    static double apart(const Rt& a, const Rt& b) { double s = 0; for (int i = 0; i < 3; ++i) s += (a.t[i] - b.t[i]) * (a.t[i] - b.t[i]); return angleBetween(a, b) + sqrt(s) / 30; }
    void restart() { have = 0; open = false; }
    // The real camera of the previous frame.
    void truth(const Rt& B) {
        if (!open) return; open = false;
        if (have) { for (int g = 0; g < kGuess; ++g) { double e = apart(guess[g], B); err[g] += (e - err[g]) * (seen < 10 ? 1. / (seen + 1) : .1); } ++seen; last = apart(guess[best], B); for (int g = 0; g < kGuess; ++g) if (err[g] < .8 * err[best]) best = g; }
        B2 = have ? B1 : B; A2 = have ? A1 : A; B1 = B; A1 = A; if (have < 2) ++have;
        Rt with = B2; for (int i = 0; i < 3; ++i) with.t[i] += A1.t[i] - A2.t[i];
        if (apart(B1, B2) > .5 && apart(B1, with) > .5) { B2 = B1; A2 = A1; }       // moved neither little nor along with the aircraft: the view was switched, that isn't speed
    }
    void predict(const Rt& An) {
        Rt R1 = mul(inv(A1), B1), R2 = mul(inv(A2), B2), v = mul(inv(B2), B1);
        guess[0] = B1; guess[1] = mul(B1, v);                                       // stands still, keeps moving
        guess[2] = mul(An, R1); guess[3] = mul(guess[2], mul(inv(R2), R1));         // fixed to the aircraft, and with its own movement
        guess[4] = B1; guess[5] = guess[1]; for (int i = 0; i < 3; ++i) { double d = An.t[i] - A1.t[i]; guess[4].t[i] = B1.t[i] + d; guess[5].t[i] = 2 * B1.t[i] - B2.t[i] + d - (A1.t[i] - A2.t[i]); }     // follows its position only
        guess[6] = mul(level(An), mul(inv(level(A1)), B1));                         // follows position and heading, horizon level
    }
};

struct World {
    enum { kCombos = 12, kWindow = 45, kLags = 3 };
    TaaShare* sh = nullptr; Rt S; bool haveS = false, havePos = false; int combo = 10; double resRot = 0, resPos = 0;
    struct Row { Rt T[kCombos]; }; std::deque<Row> rows;
    Rt lastHead; LONG64 lastSeq = -1;                       // previous frame, calibrated one frame late
    Rt prevA[kLags]; bool prevOk[kLags]{}; float radius = 10; bool external = false;
    // which sample matches the picture, judged by the picture itself: 0..2 = one older / newest / one newer than at xrLocateViews
    double score[kLags + 1]{}; int measured = 0; int lag = 1; bool trusted = true;
    struct Judged { double score[kLags + 1]{}; int measured = 0, lag = 1; bool trusted = true; } other;     // the same for the other kind of view
    Rig rig[kLags][2]; int bare = -1; double stepWas[kLags]{}; Rt X[kLags]; double mid[kLags][3]{}; bool outside = true, cut = false;                 // X: like D, for the aircraft; mid: where it is, headset space

    void reset() { for (auto& p : prevOk) p = false; for (auto& r : rig) for (auto& g : r) g.restart(); lastSeq = -1; }
    void swapJudged() { Judged k; memcpy(k.score, score, sizeof score); k.measured = measured; k.lag = lag; k.trusted = trusted; memcpy(score, other.score, sizeof score); measured = other.measured; lag = other.lag; trusted = other.trusted; other = k; }
    void restart() { TaaShare* k = sh; bool o = outside; *this = World(); sh = k; outside = o; }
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
        cut = false; if (!sh || !count()) return;
        if (!external) calibrate(); lastHead = headOf(l, r); lastSeq = seq;
        TaaSample s; if (!get(seq - 1, s)) { reset(); return; }
        radius = s.radius; if ((s.external != 0) != external) { external = s.external != 0; rows.clear(); reset(); swapJudged(); cut = true; }
        double sp = sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2]);
        for (int c = 0; c < kLags; ++c) {
            if (!get(seq - 2 + c, s)) { prevOk[c] = false; continue; }
            Rt A = acf(s); double d = 0; for (int i = 0; i < 3; ++i) d += (A.t[i] - prevA[c].t[i]) * (A.t[i] - prevA[c].t[i]);
            if (prevOk[c] && haveS && !external && sqrt(d) < 3 + .6 * sp) { D[c] = mul(inv(S), mul(mul(inv(prevA[c]), A), S)); ok[c] = true; }   // larger = moved by the sim, not flown
            prevA[c] = A; prevOk[c] = true;
            if (external && outside) {
                // rig[c][1]: as if the camera values leave out the head. Both run; the one that predicts clearly better is used.
                if (bare < 0) bare = combo & 1; Rt H = headOf(l, r); TaaSample v; LONG64 at = seq - 2 + c + ((combo >> 1) & 1); const double step = sqrt(d);
                bool same = step < 3 + .6 * sp || (stepWas[c] > 0 && fabs(step - stepWas[c]) < .3 * stepWas[c]); stepWas[c] = step;      // a step like the last one is flying too: replay may report no speed
                for (int m = 0; m < 2; ++m) {
                    Rig& g = rig[c][m]; auto real = [&](LONG64 i, const Rt& h, Rt& B) { if (!get(i, v)) return false; B = fromEuler(v.camPsi, v.camTheta, v.camPhi, v.cam[0], v.cam[1], v.cam[2]); if (!m) B = mul(B, inv(h)); return true; };
                    Rt B; if (g.open) { if (real(g.cam, g.H, B)) g.truth(B); else g.restart(); }
                    if (g.have && same) {
                        g.predict(A); if (m == bare) {
                            if (!real(at, H, B)) B = g.guess[g.best]; Rt b = inv(g.B1); D[c] = mul(b, B); X[c] = mul(b, mul(mul(g.A1, inv(A)), B)); Rt i = inv(B); for (int k = 0; k < 3; ++k) mid[c][k] = i.t[k] + i.R[k][0] * A.t[0] + i.R[k][1] * A.t[1] + i.R[k][2] * A.t[2]; ok[c] = true;
                        }
                    } else if (g.have) g.restart();
                    g.H = H; g.A = A; g.cam = at; g.open = true;
                }
                const Rig &u = rig[c][bare], &o = rig[c][1 - bare]; if (c == lag && u.seen > 20 && o.err[o.best] < .5 * u.err[u.best] && u.err[u.best] > 5e-5) { bare = 1 - bare; cut = true; }
            }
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
