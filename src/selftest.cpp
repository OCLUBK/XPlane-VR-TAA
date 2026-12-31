// Headset-free test of taa.dll. A fake game ray-casts a hard-edged two-depth scene
// with one sample per pixel; the result the "runtime" receives is compared with a
// 64-sample reference. usage: selftest still|move [w h]   (settings come from taa.ini)
#include <windows.h>
#include <d3d11.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>
#include "world.h"

static int W = 320, H = 256;       // per eye
static ID3D11Device* dev; static ID3D11DeviceContext* ctx; static ID3D11Texture2D *eye[3], *dep[3], *stage;
static uint32_t cur[2]; static int out[2]; static XrTime now = 1000000000;
static const XrFovf kFov[2] = {{-0.80f, 0.70f, 0.75f, -0.80f}, {-0.70f, 0.80f, 0.75f, -0.80f}};
static XrPosef pose[2]; static std::vector<uint8_t> got; static int bad = 0; static bool grab = false; static uint32_t lastRel; static bool keep = false;

#define F(n) static XrResult XRAPI_CALL n
F(rDI)(XrInstance) { return XR_SUCCESS; }
F(rCS)(XrInstance, const XrSessionCreateInfo*, XrSession* s) { *s = (XrSession)1; return XR_SUCCESS; }
F(rDS)(XrSession) { return XR_SUCCESS; }
F(rCSc)(XrSession, const XrSwapchainCreateInfo* c, XrSwapchain* s) { *s = (XrSwapchain)(uintptr_t)(c->usageFlags & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ? 2 : 1); return XR_SUCCESS; }
F(rDSc)(XrSwapchain) { return XR_SUCCESS; }
F(rEn)(XrSwapchain s, uint32_t cap, uint32_t* n, XrSwapchainImageBaseHeader* h) { *n = 3; if (cap) for (int i = 0; i < 3; ++i) ((XrSwapchainImageD3D11KHR*)h)[i].texture = (uintptr_t)s == 2 ? dep[i] : eye[i]; return XR_SUCCESS; }
F(rAq)(XrSwapchain s, const XrSwapchainImageAcquireInfo*, uint32_t* i) { int k = (int)(uintptr_t)s - 1; if (out[k]++) ++bad; cur[k] = (cur[k] + 1) % 3; *i = cur[k]; return XR_SUCCESS; }
F(rRl)(XrSwapchain s, const XrSwapchainImageReleaseInfo*) { int k = (int)(uintptr_t)s - 1; if (--out[k]) ++bad; if (k == 0) lastRel = cur[0]; return XR_SUCCESS; }
F(rWf)(XrSession, const XrFrameWaitInfo*, XrFrameState* f) { now += 11111111; f->predictedDisplayTime = now; return XR_SUCCESS; }
F(rLv)(XrSession, const XrViewLocateInfo*, XrViewState*, uint32_t, uint32_t* n, XrView* v) { *n = 2; for (int e = 0; e < 2; ++e) { v[e].fov = kFov[e]; v[e].pose = pose[e]; } return XR_SUCCESS; }
F(rEf)(XrSession, const XrFrameEndInfo* e) {
    if (out[0] || out[1]) ++bad;                                  // everything must be released by now
    auto* p = (const XrCompositionLayerProjection*)e->layers[0];
    static int n = 0; if (++n > 5) for (int k = 0; k < 2; ++k) if (memcmp(&p->views[k].fov, &kFov[k], sizeof(XrFovf)) || !p->views[k].next == keep) ++bad;   // unshifted FOV; depth removed, or kept for VectorXR
    if (grab) {
        ctx->CopyResource(stage, eye[lastRel]); D3D11_MAPPED_SUBRESOURCE m; ctx->Map(stage, 0, D3D11_MAP_READ, 0, &m);
        got.resize(W * 2 * H); for (int y = 0; y < H; ++y) for (int x = 0; x < W * 2; ++x) got[y * W * 2 + x] = ((uint8_t*)m.pData)[y * m.RowPitch + x * 4 + 1]; if (getenv("PIC")) { extern std::vector<uint8_t> rgbNow; rgbNow.resize(W * 2 * H * 3); for (int y = 0; y < H; ++y) for (int x = 0; x < W * 2; ++x) memcpy(&rgbNow[(y * W * 2 + x) * 3], (uint8_t*)m.pData + y * m.RowPitch + x * 4, 3); } if (getenv("DUMP")) { FILE* o; fopen_s(&o, "dump.raw", "wb"); for (int y = 0; y < H; ++y) fwrite((char*)m.pData + y * m.RowPitch, 4, W, o); fclose(o); } ctx->Unmap(stage, 0);
    }
    return XR_SUCCESS;
}
F(rPe)(XrInstance, XrEventDataBuffer*); F(rVm)(XrSession, XrViewConfigurationType, uint32_t, XrVisibilityMaskTypeKHR, XrVisibilityMaskKHR*);
F(rG)(XrInstance, const char* n, PFN_xrVoidFunction* f) {
#define M(a, b) if (!strcmp(n, a)) { *f = (PFN_xrVoidFunction)b; return XR_SUCCESS; }
    M("xrPollEvent", rPe) if (getenv("MASK") && (atoi(getenv("MASK")) & 1)) { M("xrGetVisibilityMaskKHR", rVm) }
    M("xrDestroyInstance", rDI) M("xrCreateSession", rCS) M("xrDestroySession", rDS) M("xrCreateSwapchain", rCSc) M("xrDestroySwapchain", rDSc) M("xrEnumerateSwapchainImages", rEn)
    M("xrAcquireSwapchainImage", rAq) M("xrReleaseSwapchainImage", rRl) M("xrWaitFrame", rWf) M("xrLocateViews", rLv) M("xrEndFrame", rEf) return XR_ERROR_FUNCTION_UNSUPPORTED; }
static const int kMask = getenv("MASK") ? atoi(getenv("MASK")) : 0; static float mr = .8f; static bool changed = false; static int asked = 0;
F(rCr)(const XrInstanceCreateInfo* c, const XrApiLayerCreateInfo*, XrInstance* i) { for (uint32_t k = 0; k < c->enabledExtensionCount; ++k) if (!(kMask & 1)) return XR_ERROR_EXTENSION_NOT_PRESENT; *i = (XrInstance)1; return XR_SUCCESS; }
static void corner(int e, int k, float g, float* x, float* y) { float l = tanf(kFov[e].angleLeft), r = tanf(kFov[e].angleRight), u = tanf(kFov[e].angleUp), d = tanf(kFov[e].angleDown), a = (k + .5f) * .78539816f; *x = (l + r) / 2 + (r - l) / 2 * g * mr / .92388f * cosf(a); *y = (u + d) / 2 + (u - d) / 2 * g * mr / .92388f * sinf(a); }   // octagon
static bool inMask(int e, float x, float y, float g) { for (int k = 0; k < 8; ++k) { float a, b, c, d; corner(e, k, g, &a, &b); corner(e, (k + 1) % 8, g, &c, &d); if ((c - a) * (y - b) - (d - b) * (x - a) < 0) return false; } return true; }
F(rVm)(XrSession, XrViewConfigurationType, uint32_t e, XrVisibilityMaskTypeKHR t, XrVisibilityMaskKHR* m) {
    if (t != XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR) ++bad; ++asked; m->vertexCountOutput = 8; m->indexCountOutput = 18; if (!m->vertexCapacityInput) return XR_SUCCESS; if (m->vertexCapacityInput < 8 || m->indexCapacityInput < 18) return XR_ERROR_SIZE_INSUFFICIENT;
    for (int k = 0; k < 8; ++k) corner(e, k, 1, &m->vertices[k].x, &m->vertices[k].y); for (int k = 0; k < 6; ++k) { m->indices[k * 3] = 0; m->indices[k * 3 + 1] = k + 1; m->indices[k * 3 + 2] = k + 2; } return XR_SUCCESS; }
F(rPe)(XrInstance, XrEventDataBuffer* e) { if (!changed) return XR_EVENT_UNAVAILABLE; changed = false; e->type = XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR; return XR_SUCCESS; }


// Scene: a slatted panel 0.7 m away in front of a slanted checker wall 20 m away.
struct Cam { float yaw, x, y; double z; };      // wall camera when the aircraft itself moves
static bool fly = false; static const bool glass = getenv("GLASS") != nullptr, ground = getenv("GROUND") != nullptr; static Cam wcam[2];
static const bool detail = getenv("DETAIL") != nullptr, mover = getenv("MOVER") != nullptr; static float T = 0; static int cls = 0;   // cls: 0 world, 1 panel, 2 mover, 3 where the mover just was
static bool outv = false; static Cam acam[2];
static float mdist() { static const float d = getenv("MDIST") ? (float)atof(getenv("MDIST")) : 1.02f; return d; }
static float wall(float x, float y, float base, float* invz) {
    cls = 0; if (detail) { float a = (x * .8f + y * .6f) / .9f; a -= floorf(a); if (a < .045f) base = .04f; }
    if (mover) { float c = -14 + 9 * T, r = c - 9 * .033f * 6; if (y > .5f && y < 4.f) { if (x > c - 2.f && x < c + 2.f) { cls = 2; *invz *= mdist(); return sinf(x * 9) > 0 ? .02f : .06f; } if (x > r - 2.f && x <= c - 2.f) cls = 3; } }
    return base;
}
static float shade(const XrPosef& p, float tx, float ty, float* invz) {
    float a = 2 * asinf(p.orientation.y), c = cosf(a), s = sinf(a), dx = c * tx - s, dz = -s * tx - c, dy = ty;   // yaw only
    float k = (-0.7f - p.position.z) / dz, x = p.position.x + dx * k, y = p.position.y + dy * k;
    float u = x * .94f + y * .34f; float fr = u / .11f - floorf(u / .11f);
    if (outv && !(y < -.3f && fr < .55f)) {      // the aircraft: a striped shape at its own place
        const Cam& w = acam[&p == &pose[1] || p.position.x == pose[1].position.x]; float c2 = cosf(w.yaw), s2 = sinf(w.yaw), ex = c2 * tx - s2, ez = -s2 * tx - c2, k2 = (float)-w.z / ez, ax = w.x + ex * k2, ay = w.y + dy * k2;
        if (k2 > 0 && ((fabsf(ax) < 4.5f && fabsf(ay) < .7f) || (fabsf(ax) < .35f && ay > 0 && ay < 2.5f))) { *invz = 1 / k2; cls = 2; float g = ax / .45f + ay / .3f; return g - floorf(g) < .5f ? .75f : .15f; }
    }
    if (y < (outv ? -.3f : 0.f) && fr < .55f) { *invz = 1 / k; cls = 1; float g = y / (detail && x * 3 - floorf(x * 3) < .5f ? .012f : .045f) + x * .8f; return (g - floorf(g)) < .5f ? .70f : .12f; }
    if (fly) { const Cam& w = wcam[&p == &pose[1] || p.position.x == pose[1].position.x]; c = cosf(w.yaw); s = sinf(w.yaw); dx = c * tx - s; dz = -s * tx - c; k = (-20.f - (float)w.z) / dz; if (ground) { k = dy < -.0375f ? (-30.f - w.y) / dy : 800.f; } x = w.x + dx * k; y = w.y + dy * k; *invz = 1 / k; if (ground) { float z = (float)w.z + dz * k, m = k >= 800 ? 40.f : 4.f; int q = (int)floorf((x * .97f + (k >= 800 ? y : z) * .24f) / m) + (int)floorf(((k >= 800 ? y : z) * .97f - x * .24f) / m); return q & 1 ? .75f : .3f; } }
    else { k = (-20.f - p.position.z) / dz; x = p.position.x + dx * k; y = p.position.y + dy * k; *invz = 1 / k; }
    int q = (int)floorf((x * .97f + y * .24f) / 1.3f) + (int)floorf((y * .97f - x * .24f) / 1.3f); return wall(x, y, q & 1 ? .85f : .25f, invz);
}
static uint8_t srgb(float l) { return (uint8_t)(255 * (l <= .0031308f ? 12.92f * l : 1.055f * powf(l, 1 / 2.4f) - .055f) + .5f); }
static void tb(const XrFovf& f, float* l, float* t, float* w, float* h) { *l = tanf(f.angleLeft); *t = tanf(f.angleUp); *w = tanf(f.angleRight) - *l; *h = tanf(f.angleDown) - *t; }

static const bool picTest = getenv("PIC") != nullptr, picTwo = picTest && atoi(getenv("PIC")) == 2;      // 2: outside gets half the values of the cockpit; only the menu behaviour is checked
 std::vector<uint8_t> rgbNow; static std::vector<uint8_t>& rgb = rgbNow;
static float curve(float l, const float* p) { float b = p[0]; l = b >= 0 ? l * (1 + 1.5f * b) / (1 + 1.5f * b * l) : l / (1 - 1.5f * b * (1 - l)); l += p[1] * (l * l * (3 - 2 * l) - l); float d = 1 - l; l += 2 * p[2] * l * d * d * d; return l - .3f * p[3] * l * l * l; }
static void picOf(const uint8_t* in, const float* p, float* out) {
    float c[3], l0, l; for (int i = 0; i < 3; ++i) { float s = in[i] / 255.f; c[i] = sqrtf(s <= .04045f ? s / 12.92f : powf((s + .055f) / 1.055f, 2.4f)); } l0 = .25f * c[0] + .6f * c[1] + .15f * c[2]; l = curve(l0, p); for (float& x : c) x *= l / (l0 > 1e-4f ? l0 : 1e-4f);
    auto hi = [&] { return c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]); }; float lo = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]), sat = hi() - lo; sat = sat > 1 ? 1 : sat < 0 ? 0 : sat;
    float k = p[4] >= 0 ? 1 + p[4] * (1 - sat) : 1 + p[4] * (1 - .5f * sat); for (float& x : c) x = l + (x - l) * k; float m = hi(); if (m > 1) for (float& x : c) x = l + (x - l) * (1 - l) / (m - l > 1e-4f ? m - l : 1e-4f);
    for (int i = 0; i < 3; ++i) { float x = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]; x *= x; out[i] = 255 * (x <= .0031308f ? 12.92f * x : 1.055f * powf(x, 1 / 2.4f) - .055f); }
}
static double picDiff(const std::vector<uint8_t>& base, const int* s) { float p[5], q[3]; double sum = 0; for (int i = 0; i < 5; ++i) p[i] = s[i] / 100.f; for (size_t o = 0; o < rgb.size(); o += 3) { picOf(&base[o], p, q); for (int i = 0; i < 3; ++i) sum += fabs(rgb[o + i] - q[i]); } return sum / rgb.size(); }
static int picMain(int f) {      // returns errors; called after each frame
    static const int set[9][5] = {{0, 0, 0, 0, 0}, {60, 0, 0, 0, 0}, {-60, 0, 0, 0, 0}, {0, 70, 0, 0, 0}, {0, -70, 0, 0, 0}, {0, 0, 80, 0, 0}, {0, 0, 0, 80, 0}, {0, 0, 0, 0, 90}, {40, 30, 60, 50, -50}}; static std::vector<uint8_t> base; static TaaShare* sh = taaOpenShare(); int e = 0;
    if (f == 40) base = rgb; if (f < 40) return 0; int k = (f - 40) / 5, w = (f - 40) % 5;
    if (f == 100 || f == 112 || f == 114 || f == 145) { bool menu = f == 112 || f == 114, half = f == 114; double d = picDiff(base, set[1]); bool ok = menu ? rgb == base : picTwo ? rgb != base && d > 1 : d < 1; if (half) ok = rgb == base; printf("  %s: %s (%.2f)\n", f == 100 ? "plugin silent for 6 frames, a hitch: picture stays" : f == 145 ? "back in the cockpit: picture is back" : "menu, plugin silent: X-Plane's own colours", ok ? "ok" : "FAILED", d); return !ok; }
    if (f == 125) { double d = picDiff(base, set[1]); bool ok = d > 1 && rgb != base; printf("  fading in: %s\n", ok ? "ok" : "FAILED"); return !ok; }
    if (k > 9) return 0;
    if (w == 4 && f > 40) { const int* s = set[k % 9]; float p[5]; for (int i = 0; i < 5; ++i) p[i] = s[i] / 100.f; double sum = 0, worst = 0; for (size_t o = 0; o < rgb.size(); o += 3) { float q[3]; if (k % 9) picOf(&base[o], p, q); else for (int i = 0; i < 3; ++i) q[i] = base[o + i]; for (int i = 0; i < 3; ++i) { double d = fabs(rgb[o + i] - q[i]); sum += d; if (d > worst) worst = d; } }
        printf("  %4d %4d %4d %4d %4d: difference from the formula, average %.2f, worst %.1f of 255\n", s[0], s[1], s[2], s[3], s[4], sum / rgb.size(), worst); if (sum / rgb.size() > 1 || worst > (k % 9 ? 6 : 0)) e += !picTwo; for (int i = 0; i < 5; ++i) { sh->pic[i] = set[(k + 1) % 9][i] / 100.f; sh->picOut[i] = sh->pic[i] * (picTwo ? .5f : 1); sh->picOn = 1; } }
    return e;
}
static int picCurves() { int e = 0, n = 0; for (int a = -2; a <= 2; ++a) for (int b = -2; b <= 2; ++b) for (int c = 0; c <= 2; ++c) for (int d = 0; d <= 2; ++d) { float p[4] = {a / 2.f, b / 2.f, c / 2.f, d / 2.f}, last = -1e-6f; ++n; for (int i = 0; i <= 1000; ++i) { float v = curve(i / 1000.f, p); if (v < last - 1e-6f || v < -1e-6f || v > 1.00001f) { ++e; break; } last = v; } } printf("  %d combinations of settings: %d that go outside black..white or turn light and dark around\n", n, e); return e; }

int main(int argc, char** argv) {
    fly = argc > 1 && !strncmp(argv[1], "fly", 3); outv = argc > 1 && !strncmp(argv[1], "out", 3); fly |= outv; bool tower = outv && strstr(argv[1], "tower"); bool move = fly || (argc > 1 && !strcmp(argv[1], "move"));
    bool late = argc > 1 && strstr(argv[1], "late"), nohead = argc > 1 && strstr(argv[1], "nohead"), noplug = argc > 1 && strstr(argv[1], "noplug");
    TaaShare* sh = fly && !noplug ? taaOpenShare() : nullptr; Rt prevV; double ax = 0; if (argc > 3) { W = atoi(argv[2]); H = atoi(argv[3]); }
    bool big = W > 2000;            // timing only
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return 2;
    D3D11_TEXTURE2D_DESC d{}; d.Width = W * 2; d.Height = H; d.MipLevels = d.ArraySize = 1; d.SampleDesc.Count = 1; d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    D3D11_TEXTURE2D_DESC z = d; z.Format = DXGI_FORMAT_R32_TYPELESS; z.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (getenv("NO_SAMPLE")) { d.BindFlags = D3D11_BIND_RENDER_TARGET; z.BindFlags = D3D11_BIND_DEPTH_STENCIL; z.Format = DXGI_FORMAT_D32_FLOAT; }
    for (int i = 0; i < 3; ++i) if (FAILED(dev->CreateTexture2D(&d, nullptr, &eye[i])) || FAILED(dev->CreateTexture2D(&z, nullptr, &dep[i]))) return 3;
    D3D11_TEXTURE2D_DESC st = d; st.Usage = D3D11_USAGE_STAGING; st.BindFlags = 0; st.CPUAccessFlags = D3D11_CPU_ACCESS_READ; dev->CreateTexture2D(&st, nullptr, &stage);
    HMODULE m = LoadLibraryA("taa.dll"); if (!m) { puts("taa.dll not loaded"); return 4; }
    auto neg = (PFN_xrNegotiateLoaderApiLayerInterface)GetProcAddress(m, "xrNegotiateLoaderApiLayerInterface"); if (!neg) return 5;
    XrNegotiateLoaderInfo li{XR_LOADER_INTERFACE_STRUCT_LOADER_INFO, 1, sizeof(li), 1, 1, XR_MAKE_VERSION(1, 0, 0), XR_MAKE_VERSION(1, 1, 0)};
    XrNegotiateApiLayerRequest rq{XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST, 1, sizeof(rq)}; if (XR_FAILED(neg(&li, "XR_APILAYER_XPTAA", &rq))) return 6;
    XrApiLayerNextInfo ni{XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO, 1, sizeof(ni), "XR_APILAYER_XPTAA", rG, rCr, nullptr}, vx{XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO, 1, sizeof(vx), "XR_APILAYER_DIENERTECH_VECTORXR", rG, rCr, nullptr};
    if ((keep = getenv("FAKE_VECTORXR") != nullptr)) ni.next = &vx;
    XrApiLayerCreateInfo ci{XR_LOADER_INTERFACE_STRUCT_API_LAYER_CREATE_INFO, 1, sizeof(ci), nullptr, "", &ni};
    XrInstanceCreateInfo ic{XR_TYPE_INSTANCE_CREATE_INFO}; strcpy_s(ic.applicationInfo.applicationName, "selftest"); XrInstance inst; if (XR_FAILED(rq.createApiLayerInstance(&ic, &ci, &inst))) return 7;
#define L(T, v, n) T v; if (XR_FAILED(rq.getInstanceProcAddr(inst, n, (PFN_xrVoidFunction*)&v))) return 8;
    L(PFN_xrCreateSession, cs, "xrCreateSession") L(PFN_xrCreateSwapchain, csc, "xrCreateSwapchain") L(PFN_xrEnumerateSwapchainImages, en, "xrEnumerateSwapchainImages") L(PFN_xrAcquireSwapchainImage, aq, "xrAcquireSwapchainImage")
    L(PFN_xrReleaseSwapchainImage, rl, "xrReleaseSwapchainImage") L(PFN_xrWaitFrame, wf, "xrWaitFrame") L(PFN_xrLocateViews, lv, "xrLocateViews") L(PFN_xrEndFrame, ef, "xrEndFrame") L(PFN_xrDestroySession, ds, "xrDestroySession") L(PFN_xrDestroyInstance, xi, "xrDestroyInstance")
    XrGraphicsBindingD3D11KHR gb{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR, nullptr, dev}; XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO, &gb}; XrSession s; cs(inst, &sc, &s);
    XrSwapchain c1, c2; XrSwapchainCreateInfo w{XR_TYPE_SWAPCHAIN_CREATE_INFO}; w.width = W * 2; w.height = H; w.arraySize = w.sampleCount = 1; w.usageFlags = 0x11; w.format = 29; csc(s, &w, &c1); w.usageFlags = 0x12; w.format = 40; csc(s, &w, &c2);
    XrSwapchainImageD3D11KHR im[3] = {{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR}, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR}, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR}}; uint32_t n; en(c1, 3, &n, (XrSwapchainImageBaseHeader*)im); en(c2, 3, &n, (XrSwapchainImageBaseHeader*)im);

    const float nearZ = 437686.f, farZ = 0.00840396f;
    std::vector<uint32_t> px(W * 2 * H); std::vector<float> dz(W * 2 * H); std::vector<uint8_t> prevGot;
    double eRaw = 0, eTaa = 0, fRaw = 0, fTaa = 0; int cnt = 0, frames = big ? (getenv("FRAMES") ? atoi(getenv("FRAMES")) : 400) : picTest ? 150 : 96; std::vector<uint8_t> raw, prevRaw;
    for (int f = 0; f < frames; ++f) {
        if (argc > 2 && !strcmp(argv[2], "toggle") && (f == 45 || f == 75)) { FILE* o; fopen_s(&o, "taa.ini", "w"); fprintf(o, "enabled=%d\n", f == 75); fclose(o); }
        if (kMask) { if (kMask == 3 && f == 60) { mr = .9f; changed = true; } static PFN_xrPollEvent pe = nullptr; if (!pe) rq.getInstanceProcAddr(inst, "xrPollEvent", (PFN_xrVoidFunction*)&pe); XrEventDataBuffer eb{XR_TYPE_EVENT_DATA_BUFFER}; pe(inst, &eb); }
        T = f * .033f; float t = f * .033f, yaw = move ? .06f * sinf(t * 1.7f) : 0;
        for (int e = 0; e < 2; ++e) { pose[e].orientation = {0, sinf(yaw / 2), 0, cosf(yaw / 2)}; pose[e].position = {(e ? .03f : -.03f) + (move ? .05f * sinf(t * 2.1f) : 0), move ? .03f * sinf(t * 1.3f) : 0, move ? .02f * sinf(t) : 0}; }
        if (strstr(argv[1], "menu")) { static TaaShare* ms = taaOpenShare(); if (f == 5) ms->wantActive = 1; if (f == 9) { if (ms->active != 1) ++bad; ms->wantActive = 2; ms->wantSharp = ms->wantSharpOut = 1; } if (f == 30 && (ms->active != 2 || ms->frames < 15 || ms->noDepth)) ++bad; }
        TaaSample smp{}; if (picTest && (f < 95 || f >= 115)) { static TaaShare* ps = taaOpenShare(); ps->picOn = 1; InterlockedIncrement64(&ps->count); }     // 95 to 114: a menu
        if (outv) {
            auto axAt = [&](int g) { double a = 0; for (int k = 0; k <= g; ++k) a += (strstr(argv[1], "fast") ? 600 : 6) * .033 * (1 + (strstr(argv[1], "fast") ? .1 : 1) * .4 * sin(k * 1.9)); return a; };
            auto plane = [&](int g) { double u = g * .033; return fromEuler(6 * sin(u * .9), 0, 0, axAt(g), .2 * sin(u * 2), .3 * sin(u)); };
            auto rigAt = [&](int g) { double u = g * .033; return tower ? fromEuler(0, 0, 0, axAt(68), 1, 15) : fromEuler(4 * sin(u * .9 - .3), 0, 0, axAt(g) + .5 * sin(u * .7), 1 + .2 * sin(u * 1.1), 15 + .3 * sin(u)); };
            Rt A = plane(f), B = rigAt(f); static Rt lastV; const double dg = 57.29577951308232;
            for (int e = 0; e < 2; ++e) { const XrPosef& q = pose[e]; Rt E = mul(B, fromQuat(0, q.orientation.y, 0, q.orientation.w, q.position.x, q.position.y, q.position.z)), F = mul(inv(A), E); wcam[e] = {(float)atan2(E.R[0][2], E.R[0][0]), (float)E.t[0], (float)E.t[1], E.t[2]}; acam[e] = {(float)atan2(F.R[0][2], F.R[0][0]), (float)F.t[0], (float)F.t[1], F.t[2]}; }
            Rt V = mul(B, headOf(pose[0], pose[1])); if (f == 0) lastV = V; for (int i = 0; i < 3; ++i) { smp.pos[i] = A.t[i]; smp.cam[i] = (float)lastV.t[i]; }
            smp.psi = (float)(-atan2(A.R[0][2], A.R[0][0]) * dg); smp.camPsi = (float)(-atan2(lastV.R[0][2], lastV.R[0][0]) * dg); smp.vel[0] = 6; smp.radius = 9; smp.external = 1; smp.agl = -1; if (strstr(argv[1], "far")) { smp.pos[0] += 40000; smp.pos[2] -= 40000; smp.cam[0] = (float)(lastV.t[0] + 40000); smp.cam[2] = (float)(lastV.t[2] - 40000); } if (strstr(argv[1], "fast")) smp.vel[0] = 0; lastV = strstr(argv[1], "nohead") ? B : V; if (strstr(argv[1], "bad")) { smp.camPsi += 3 * (float)sin(f * 1.7); smp.cam[0] += (float)sin(f * 2.3); smp.cam[2] += (float)cos(f * 1.1); } if (sh) taaPublish(sh, smp);
        }
        if (fly && !outv) {      // aircraft: 6 m/s sideways with uneven frame times, turning; seat turned 11 degrees in the aircraft
            ax += 6 * .033 * (1 + .4 * sin(f * 1.9)); const double dg = 57.29577951308232; double psi = 4 * sin(t * .9);
            Rt A = fromEuler(psi, 0, 0, ax, 0, .3 * sin(t)), S = fromEuler(-11, 0, 0, .3, .5, -.4), Hd = headOf(pose[0], pose[1]), V = nohead ? mul(A, S) : mul(mul(A, S), Hd);
            for (int e = 0; e < 2; ++e) { const XrPosef& q = pose[e]; Rt E = mul(mul(A, S), fromQuat(0, q.orientation.y, 0, q.orientation.w, q.position.x, q.position.y, q.position.z)); wcam[e] = {(float)atan2(E.R[0][2], E.R[0][0]), (float)E.t[0], (float)E.t[1], E.t[2]}; }
            if (late) std::swap(V, prevV);      // camera values one frame behind
            smp.pos[0] = A.t[0]; smp.pos[1] = A.t[1]; smp.pos[2] = A.t[2]; smp.psi = (float)psi; for (int i = 0; i < 3; ++i) smp.cam[i] = (float)V.t[i];
            smp.camPsi = (float)(-atan2(V.R[0][2], V.R[0][0]) * dg); smp.vel[0] = 6; smp.radius = 5; smp.agl = ground ? (float)smp.pos[1] + 30 : -1; if (strstr(argv[1], "bad")) { smp.pos[0] = -smp.pos[0]; smp.cam[0] = -smp.cam[0]; }
            if (sh && !late) taaPublish(sh, smp);
        }
        XrFrameState fs{XR_TYPE_FRAME_STATE}; wf(s, nullptr, &fs); XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}; XrViewState vs{XR_TYPE_VIEW_STATE};
        XrViewLocateInfo l{XR_TYPE_VIEW_LOCATE_INFO}; l.displayTime = fs.predictedDisplayTime; lv(s, &l, &vs, 2, &n, v); if (sh && late) taaPublish(sh, smp);
        if (!big || f == 0) for (int e = 0; e < 2; ++e) {
            float a, b, tw, th; tb(v[e].fov, &a, &b, &tw, &th);
            for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
                float iz, c = shade(v[e].pose, a + (x + .5f) / W * tw, b + (y + .5f) / H * th, &iz); uint32_t g = srgb(c); int o = y * W * 2 + e * W + x;
                px[o] = 0xFF000000u | g * 0x010101u; if (picTest) px[o] = 0xFF000000u | (g * (x * 255 / W) / 255) | (g << 8) | ((g * (255 - y * 200 / H) / 255) << 16); if (glass && iz < .5f) iz = 1 / .9f; dz[o] = (iz - 1 / nearZ) / (1 / farZ - 1 / nearZ);
            }
        }
        uint32_t i; aq(c1, nullptr, &i); if (!big || f < 3) ctx->UpdateSubresource(eye[i], 0, nullptr, px.data(), W * 8, 0); rl(c1, nullptr);
        aq(c2, nullptr, &i); if (!big || f < 3) ctx->UpdateSubresource(dep[i], 0, nullptr, dz.data(), W * 8, 0); rl(c2, nullptr);
        XrCompositionLayerDepthInfoKHR di[2]; XrCompositionLayerProjectionView pv[2];
        for (int e = 0; e < 2; ++e) {
            di[e] = {XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR}; di[e].subImage.swapchain = c2; di[e].subImage.imageRect = {{e * W, 0}, {W, H}}; di[e].maxDepth = 1; di[e].nearZ = nearZ; di[e].farZ = farZ;
            pv[e] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW, &di[e]}; pv[e].fov = v[e].fov; pv[e].pose = v[e].pose; pv[e].subImage.swapchain = c1; pv[e].subImage.imageRect = di[e].subImage.imageRect;
        }
        XrCompositionLayerProjection pl{XR_TYPE_COMPOSITION_LAYER_PROJECTION}; pl.space = (XrSpace)7; pl.viewCount = 2; pl.views = pv; const XrCompositionLayerBaseHeader* ls[1] = {(XrCompositionLayerBaseHeader*)&pl};
        XrFrameEndInfo ee{XR_TYPE_FRAME_END_INFO}; ee.displayTime = fs.predictedDisplayTime; ee.layerCount = 1; ee.layers = ls;
        grab = !big && f >= 40; ef(s, &ee); if (big) { ctx->Flush(); Sleep(4); }
        if (!grab) continue;
        if (getenv("EDGE")) {      // still scene: how much each pixel near an edge between cockpit and outside changes from frame to frame
            static std::vector<uint8_t> near_, was; static double sum = 0; static long cn = 0; static int worst = 0; std::vector<float> z(W * 2 * H); for (size_t o = 0; o < z.size(); ++o) z[o] = 1 / nearZ + dz[o] * (1 / farZ - 1 / nearZ);
            if (near_.empty()) { near_.assign(z.size(), 0); for (int e = 0; e < 2; ++e) for (int y = 4; y < H - 4; ++y) for (int x = 4; x < W - 4; ++x) { int o = y * W * 2 + e * W + x; for (int j = -4; j <= 4; ++j) for (int i = -4; i <= 4; ++i) { float q = z[o + j * W * 2 + i]; if (q > 2 * z[o] || z[o] > 2 * q) near_[o] = 1; } } }
            else for (size_t o = 0; o < z.size(); ++o) if (near_[o]) { int v = abs(got[o] - was[o]); sum += v; ++cn; if (v > worst) worst = v; } was = got;
            if (f == frames - 1) { printf("edges: change %.3f per frame, worst %d, %ld samples\n", sum / cn, worst, cn); FILE* o; fopen_s(&o, "got.raw", "wb"); fwrite(got.data(), 1, got.size(), o); fclose(o); fopen_s(&o, "z.raw", "wb"); fwrite(z.data(), 4, z.size(), o); fclose(o); }
        }
        if (picTest) { bad += picMain(f); if (f == frames - 1) { bad += picCurves(); printf("picture controls: %d errors\n", bad); ds(s); xi(inst); return bad ? 1 : 0; } continue; }
        // Raw comparison image: same pose, one unshifted sample per pixel (what TAA-off looks like).
        raw.resize(W * 2 * H); bool ref = f % 4 < 2; static std::vector<float> pe; if (pe.empty()) pe.assign(W * 2 * H, 0); static double se[4], sf[2]; static int sn[4], fn[2];
        for (int e = 0; e < 2; ++e) {
            float a, b, tw, th, iz; tb(kFov[e], &a, &b, &tw, &th);
            for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
                int o = y * W * 2 + e * W + x; raw[o] = srgb(shade(pose[e], a + (x + .5f) / W * tw, b + (y + .5f) / H * th, &iz));
                float mx = a + (x + .5f) / W * tw, my = b + (y + .5f) / H * th; if ((kMask & 1) && !inMask(e, mx, my, 1.08f) && got[o] != (px[o] & 255)) ++bad;     // skipped pixels are left alone
                if (kMask && !inMask(e, mx, my, kMask == 3 && f < 60 ? 1 : .8f / mr)) continue;
                if (!ref || x < 8 || y < 8 || x >= W - 8 || y >= H - 8) continue;
                float r = 0; for (int q = 0; q < 64; ++q) r += sqrtf(shade(pose[e], a + (x + (q % 8 + .5f) / 8) / W * tw, b + (y + (q / 8 + .5f) / 8) / H * th, &iz));
                r /= 64; float g = srgb(r * r); shade(pose[e], a + (x + .5f) / W * tw, b + (y + .5f) / H * th, &iz); int k = cls; float er = got[o] - g; se[k] += er * er; ++sn[k]; if (f % 4 == 1 && k < 2) { sf[k] += fabsf(er - pe[o]); ++fn[k]; } pe[o] = er; eRaw += (raw[o] - g) * (raw[o] - g); eTaa += (got[o] - g) * (got[o] - g); ++cnt;
            }
        }
        if (!prevGot.empty()) for (size_t o = 0; o < got.size(); ++o) { fRaw += abs(raw[o] - prevRaw[o]); fTaa += abs(got[o] - prevGot[o]); }
        prevGot = got; prevRaw = raw;
        if (f == frames - 1) { if (detail || outv) { const char* a[] = {"scenery", outv ? "floating window" : "cockpit", outv ? "aircraft" : "moving object", "trail"}; printf("error:"); for (int k = 0; k < 4; ++k) printf(" %s %.2f,", a[k], sn[k] ? sqrt(se[k] / sn[k]) : 0.); printf(" flicker:"); for (int k = 0; k < 2; ++k) printf(" %s %.2f", a[k], fn[k] ? sf[k] / fn[k] : 0.); puts(""); } }
        if (f == frames - 4) {   // left halves of raw | taa, as PGM
            FILE* o; fopen_s(&o, "compare.pgm", "wb"); std::vector<uint8_t> rr(W * H); { float a, b, tw, th, iz; tb(kFov[0], &a, &b, &tw, &th); for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { float r = 0; for (int q = 0; q < 64; ++q) r += sqrtf(shade(pose[0], a + (x + (q % 8 + .5f) / 8) / W * tw, b + (y + (q / 8 + .5f) / 8) / H * th, &iz)); r /= 64; rr[y * W + x] = srgb(r * r); } } fprintf(o, "P5\n%d %d\n255\n", W * 3, H); for (int y = 0; y < H; ++y) { fwrite(&raw[y * W * 2], 1, W, o); fwrite(&got[y * W * 2], 1, W, o); fwrite(&rr[y * W], 1, W, o); } fclose(o);
        }
    }
    ds(s); xi(inst); if (kMask == 1 && asked != 4) ++bad; if (kMask == 3 && asked != 8) ++bad;
    if (big) printf("%s %dx%d per eye: protocol errors %d (timing is in taa.log)\n", argv[1], W, H, bad);
    else printf("%s: RMS error vs reference: no-AA %.2f, layer output %.2f | frame-to-frame change: no-AA %.3f, layer output %.3f | protocol errors %d\n", argv[1], sqrt(eRaw / cnt), sqrt(eTaa / cnt), fRaw / got.size() / (frames - 41), fTaa / got.size() / (frames - 41), bad);
    return bad ? 1 : 0;
}
