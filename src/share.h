// Memory shared by the X-Plane plugin and the OpenXR layer. Both live in the
// X-Plane process; the name carries the process id.
#pragma once
#include <windows.h>
#include <cstdio>
struct TaaSample {
    double pos[3];             // aircraft, local OpenGL coordinates, metres
    float psi, theta, phi;     // aircraft heading, pitch, roll, degrees
    float cam[3];              // camera, same coordinates
    float camPsi, camTheta, camPhi;
    float vel[3];              // aircraft velocity, m/s
    float radius;              // rough aircraft size, metres
    int external;              // 1 = outside view
    float agl;                 // aircraft height above the ground, metres; negative = unknown
};
struct TaaShare {
    volatile LONG64 count; TaaSample ring[64];   // newest sample is ring[(count - 1) % 64]
    // menu -> layer, 0 = nothing requested; taken once by the layer
    volatile LONG wantActive;                    // 1 = off, 2 = on
    volatile LONG wantSharp;                     // sharpness of the cockpit in thousandths + 1
    volatile LONG wantSharpOut;                  // the same for everything outside
    volatile LONG picOn;                         // 1 = pic below counts, not the settings file
    volatile float pic[5];                       // brightness, contrast, shadows, highlights, vibrance: -1..1 (cockpit)
    volatile float picOut[5];                    // the same for everything outside
    // layer -> menu
    volatile LONG active;                        // 0 = layer not running yet, 1 = off, 2 = on
    volatile LONG noDepth;                       // 1 = X-Plane sends no depth
    volatile LONG64 frames;                      // frames TAA was applied to
};
inline TaaShare* taaOpenShare() {
    char n[64]; sprintf_s(n, "Local\\XPTAA_motion_v7_%lu", GetCurrentProcessId());
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(TaaShare), n);
    return h ? (TaaShare*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(TaaShare)) : nullptr;   // kept until the process ends
}
inline void taaPublish(TaaShare* s, const TaaSample& v) { s->ring[s->count % 64] = v; InterlockedIncrement64(&s->count); }
