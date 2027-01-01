// XR_APILAYER_XPTAA - temporal anti-aliasing for X-Plane 12 in VR (stage 1).
//
// Per frame: shift each eye's FOV by a sub-pixel amount in xrLocateViews; hold
// X-Plane's xrReleaseSwapchainImage for the eye colour/depth images; in
// xrEndFrame blend them with history reprojected by head pose + depth, write the
// result back, release the images, and submit with the unshifted FOV.
//
// Stage 1 knows head motion only. The world outside a MOVING aircraft is
// protected from ghosting by history clipping, not reprojected.
#define NOMINMAX
#include <windows.h>
#include <d3d11_4.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include "vs.h"
#include "vs_mask.h"
#include "ps_resolve.h"
#include "ps_resolvea.h"
#include "ps_sharpen.h"
#include "ps_measure.h"
#include "world.h"

static const char* kLayerName = "XR_APILAYER_XPTAA";
static std::recursive_mutex g_mx;
static FILE* g_log = nullptr;
static std::wstring g_dir;

static void logf(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}
template <class T> static void drop(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ---------------------------------------------------------------- settings
struct Cfg { int enabled = 1; float blend = .07f, moving = .18f, clip = 1.1f, sharp = .35f, sharpOut = -1, jitter = 1.f; int debug = 0, world = 1, glass = 1, detail = 1, mask = 1, outside = 1; float pic[5]{}, picOut[5] = {9, 9, 9, 9, 9}; };      // 9 = not given: same as the cockpit
static const char* const kPic[5] = {"brightness", "contrast", "shadows", "highlights", "vibrance"};       // -100..100, shadows and highlights 0..100
static Cfg g_cfg;
static FILETIME g_cfgTime{};
static void loadCfg() {
    std::wstring p = g_dir + L"\\taa.ini"; WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || !CompareFileTime(&a.ftLastWriteTime, &g_cfgTime)) return;
    FILE* f = nullptr; if (_wfopen_s(&f, p.c_str(), L"r") || !f) return;
    g_cfgTime = a.ftLastWriteTime; char line[256], k[64]; float v; Cfg c;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == ';' || line[0] == '#' || sscanf_s(line, " %63[a-z_] = %f", k, (unsigned)sizeof k, &v) != 2) continue;
        auto cl = [](float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; };
        if (!strcmp(k, "enabled")) c.enabled = v != 0;
        else if (!strcmp(k, "blend")) c.blend = cl(v, .02f, 1);
        else if (!strcmp(k, "blend_moving")) c.moving = cl(v, .02f, 1);
        else if (!strcmp(k, "clip")) c.clip = cl(v, .5f, 4);
        else if (!strcmp(k, "sharpness")) c.sharp = cl(v, 0, 1);
        else if (!strcmp(k, "sharpness_outside")) c.sharpOut = cl(v, 0, 1);
        else if (!strcmp(k, "detail")) c.detail = v != 0;
        else if (!strcmp(k, "jitter")) c.jitter = cl(v, 0, 1);
        else if (!strcmp(k, "world")) c.world = v != 0;
        else if (!strcmp(k, "glass")) c.glass = v != 0;
        else if (!strcmp(k, "outside")) c.outside = v != 0;
        else if (!strcmp(k, "mask")) c.mask = v != 0;
        else if (!strcmp(k, "debug")) c.debug = (int)v;
        else for (int i = 0; i < 5; ++i) { if (!strcmp(k, kPic[i])) c.pic[i] = cl(v, i == 2 || i == 3 ? 0.f : -100.f, 100) / 100; else if (!strncmp(k, "outside_", 8) && !strcmp(k + 8, kPic[i])) c.picOut[i] = cl(v, i == 2 || i == 3 ? 0.f : -100.f, 100) / 100; }
    }
    fclose(f); if (c.sharpOut < 0) c.sharpOut = c.sharp; for (int i = 0; i < 5; ++i) if (c.picOut[i] > 1) c.picOut[i] = c.pic[i]; g_cfg = c;       // an older settings file: the same everywhere
    logf("SETTINGS: enabled=%d blend=%.2f/%.2f clip=%.2f sharpness=%.2f outside=%.2f jitter=%.2f debug=%d world=%d glass=%d detail=%d mask=%d views=%d picture=%.0f/%.0f/%.0f/%.0f/%.0f outside_picture=%.0f/%.0f/%.0f/%.0f/%.0f", c.enabled, c.blend, c.moving, c.clip, c.sharp, c.sharpOut, c.jitter, c.debug, c.world, c.glass, c.detail, c.mask, c.outside, c.pic[0] * 100, c.pic[1] * 100, c.pic[2] * 100, c.pic[3] * 100, c.pic[4] * 100, c.picOut[0] * 100, c.picOut[1] * 100, c.picOut[2] * 100, c.picOut[3] * 100, c.picOut[4] * 100);
}

// ---------------------------------------------------------------- dispatch
static PFN_xrGetInstanceProcAddr n_gipa;
static PFN_xrDestroyInstance n_DestroyInstance;
static PFN_xrCreateSession n_CreateSession;
static PFN_xrDestroySession n_DestroySession;
static PFN_xrCreateSwapchain n_CreateSwapchain;
static PFN_xrDestroySwapchain n_DestroySwapchain;
static PFN_xrEnumerateSwapchainImages n_EnumImages;
static PFN_xrAcquireSwapchainImage n_Acquire;
static PFN_xrReleaseSwapchainImage n_Release;
static PFN_xrWaitFrame n_WaitFrame;
static PFN_xrLocateViews n_LocateViews;
static PFN_xrEndFrame n_EndFrame;
static PFN_xrPollEvent n_PollEvent;                       // these two may be missing
static PFN_xrGetVisibilityMaskKHR n_GetMask;

// ---------------------------------------------------------------- state
struct Image { ID3D11Texture2D* tex = nullptr; ID3D11ShaderResourceView* srv = nullptr; ID3D11RenderTargetView* rtv = nullptr; bool triedSrv = false; };
struct Chain { XrSwapchainCreateInfo ci{}; std::vector<Image> im; std::deque<uint32_t> acquired; int held = -1; int last = -1; };
static std::map<XrSwapchain, Chain> g_chains;
static XrSwapchain g_eyeSc = XR_NULL_HANDLE, g_depSc = XR_NULL_HANDLE;

static ID3D11Device* g_dev; static ID3D11Device1* g_dev1;
static ID3D11DeviceContext* g_ctx; static ID3D11DeviceContext1* g_ctx1;
static ID3D11Multithread* g_mt; static ID3DDeviceContextState* g_state;
static ID3D11VertexShader* g_vs; static ID3D11PixelShader *g_psR, *g_psS;
static ID3D11Buffer* g_cb; static ID3D11SamplerState* g_smp; static ID3D11RasterizerState* g_rs;
struct Target { ID3D11Texture2D* tex; ID3D11ShaderResourceView* srv; ID3D11RenderTargetView* rtv; };
static Target g_hist[2]; static UINT g_hw, g_hh; static int g_cur;
static Target g_colCopy, g_depCopy;      // only used if the runtime's images can't be sampled
static ID3D11PixelShader* g_psM; static Target g_meas, g_mark;      // g_mark: debug colours, made when first needed
static ID3D11PixelShader* g_psRA; static Target g_border[2]; static int g_borderIdle = 0; static bool g_borderBad = false;      // border between cockpit and outside: only while their pictures differ
struct Probe { ID3D11Texture2D* tex = nullptr; bool busy = false; bool have[World::kLags]{}; }; static Probe g_probe[4];
static World g_world; static double g_worldMs = 0;
static uint64_t g_statWorld = 0;
static bool g_gpuOk = false, g_failed = false;

struct Prev { bool ok = false; XrPosef pose[2]{}; XrFovf fov[2]{}; XrSpace space = XR_NULL_HANDLE; };
static Prev g_prev;

struct Frame { XrTime time = 0; uint64_t idx = 0; bool taa = false, located = false; float ox = 0, oy = 0; LONG64 seq = 0; XrFovf orig[2]{}, jit[2]{}; };
static Frame g_frames[64];
static uint64_t g_next = 1;
static float g_w = 4000, g_h = 3300;     // eye size in pixels, learnt from the first frame

struct Timer { ID3D11Query *dj = nullptr, *a = nullptr, *b = nullptr; bool busy = false; };
static Timer g_tm[6];
static double g_gpuMs = 0; static int g_gpuN = 0;
static uint64_t g_statFrames = 0, g_statTaa = 0; static LARGE_INTEGER g_statT0{};
static uint64_t g_skipWhy[8];
static const char* kWhy[8] = {"", "no frame record", "view not shifted by us", "unexpected image layout", "no depth", "images not held", "GPU setup failed", ""};
static bool g_active = true, g_keepDepth = false;     // VectorXR after us uses the depth itself and does not pass it on
static uint64_t g_endCount = 0;

// ---- visible area: TAA is only drawn where the lenses can show it
struct Mask { ID3D11Buffer* buf = nullptr; ID3D11ShaderResourceView* srv = nullptr; UINT n = 0; };
static Mask g_mask[2]; static ID3D11VertexShader* g_vsM;
static XrFovf g_maskFov[2]; static volatile LONG g_maskAsk = 1; static int g_maskTries = 0, g_maskWait = 0;
static bool g_maskWas = false;      // was it used last frame
static const float kMaskGrow = 1.05f, kNever = 60000;   // a little larger than reported: generated frames can look slightly past the edge

// ---------------------------------------------------------------- maths
static void quatRows(const XrQuaternionf& q, float m[3][3]) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0][0] = 1 - 2 * (y * y + z * z); m[0][1] = 2 * (x * y - z * w); m[0][2] = 2 * (x * z + y * w);
    m[1][0] = 2 * (x * y + z * w); m[1][1] = 1 - 2 * (x * x + z * z); m[1][2] = 2 * (y * z - x * w);
    m[2][0] = 2 * (x * z - y * w); m[2][1] = 2 * (y * z + x * w); m[2][2] = 1 - 2 * (x * x + y * y);
}
static XrFovf shiftFov(const XrFovf& f, float px, float py) {
    float l = tanf(f.angleLeft), r = tanf(f.angleRight), u = tanf(f.angleUp), d = tanf(f.angleDown);
    float dx = px * (r - l) / g_w, dy = py * (u - d) / g_h;
    return XrFovf{atanf(l + dx), atanf(r + dx), atanf(u + dy), atanf(d + dy)};
}
static bool sameFov(const XrFovf& a, const XrFovf& b) {   // within about 1/50 pixel
    const float e = 5e-6f;
    return fabsf(a.angleLeft - b.angleLeft) < e && fabsf(a.angleRight - b.angleRight) < e && fabsf(a.angleUp - b.angleUp) < e && fabsf(a.angleDown - b.angleDown) < e;
}
static float halton(uint32_t i, uint32_t b) { float f = 1, r = 0; while (i) { f /= b; r += f * (i % b); i /= b; } return r; }

// ---------------------------------------------------------------- GPU objects
static void dropTarget(Target& t) { drop(t.srv); drop(t.rtv); drop(t.tex); }
static bool makeTarget(Target& t, UINT w, UINT h, DXGI_FORMAT tex, DXGI_FORMAT view, bool rt) {
    dropTarget(t);
    D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = tex; d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (rt ? D3D11_BIND_RENDER_TARGET : 0);
    if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &t.tex))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC s{}; s.Format = view; s.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; s.Texture2D.MipLevels = 1;
    if (FAILED(g_dev->CreateShaderResourceView(t.tex, &s, &t.srv))) return false;
    return !rt || SUCCEEDED(g_dev->CreateRenderTargetView(t.tex, nullptr, &t.rtv));
}
static void dropMask() { for (auto& m : g_mask) { drop(m.srv); drop(m.buf); m.n = 0; } }
static void gpuShutdown() {
    dropMask(); drop(g_vsM); g_maskWas = false; g_maskTries = g_maskWait = 0; g_maskAsk = 1;
    for (auto& h : g_hist) dropTarget(h); dropTarget(g_colCopy); dropTarget(g_depCopy); g_hw = g_hh = 0;
    for (auto& t : g_tm) { drop(t.dj); drop(t.a); drop(t.b); t.busy = false; }
    for (auto& p : g_probe) { drop(p.tex); p.busy = false; } dropTarget(g_meas); dropTarget(g_mark); drop(g_psRA); for (auto& t : g_border) dropTarget(t); g_borderBad = false; drop(g_psM); g_world.restart();
    drop(g_vs); drop(g_psR); drop(g_psS); drop(g_cb); drop(g_smp); drop(g_rs); drop(g_state); drop(g_mt);
    drop(g_ctx1); drop(g_dev1); drop(g_ctx); drop(g_dev); g_gpuOk = g_failed = false; g_prev.ok = false;
}
struct CB { float M[3][4], cur[4], prev[4], rect[4], dep[4], depK[4], prm[4], misc[4], W[3][4], wprm[4], gnd[4], jit[4], pic[4], pic2[4], X[3][4], acf[4], picB[4], picB2[4]; };
static_assert(sizeof(CB) == 384, "constant buffer layout");
static bool gpuInit() {
    if (g_gpuOk) return true; if (g_failed || !g_dev) return false;
    g_failed = true;
    if (FAILED(g_dev->QueryInterface(&g_dev1)) || FAILED(g_ctx->QueryInterface(&g_ctx1)) || FAILED(g_ctx->QueryInterface(&g_mt))) { logf("GPU: D3D11.1 interfaces missing"); return false; }
    g_mt->SetMultithreadProtected(TRUE);
    D3D_FEATURE_LEVEL fl = g_dev->GetFeatureLevel(), got;
    if (fl < D3D_FEATURE_LEVEL_11_0) { logf("GPU: feature level %x is too low", fl); return false; }
    if (fl > D3D_FEATURE_LEVEL_11_1) fl = D3D_FEATURE_LEVEL_11_1;
    UINT flags = (g_dev->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
    HRESULT h = g_dev1->CreateDeviceContextState(flags, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1), &got, &g_state);
    if (SUCCEEDED(h)) h = g_dev->CreateVertexShader(g_VS, sizeof g_VS, nullptr, &g_vs);
    if (SUCCEEDED(h)) h = g_dev->CreateVertexShader(g_VS_Mask, sizeof g_VS_Mask, nullptr, &g_vsM);
    if (SUCCEEDED(h)) h = g_dev->CreatePixelShader(g_PS_Resolve, sizeof g_PS_Resolve, nullptr, &g_psR);
    if (SUCCEEDED(h)) h = g_dev->CreatePixelShader(g_PS_ResolveA, sizeof g_PS_ResolveA, nullptr, &g_psRA);
    if (SUCCEEDED(h)) h = g_dev->CreatePixelShader(g_PS_Sharpen, sizeof g_PS_Sharpen, nullptr, &g_psS);
    if (SUCCEEDED(h)) h = g_dev->CreatePixelShader(g_PS_Measure, sizeof g_PS_Measure, nullptr, &g_psM);
    if (SUCCEEDED(h) && !makeTarget(g_meas, 96 * 4, 64, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32_FLOAT, true)) h = E_FAIL;
    for (auto& p : g_probe) if (SUCCEEDED(h)) {
        D3D11_TEXTURE2D_DESC d{}; d.Width = 96 * 4; d.Height = 64; d.MipLevels = d.ArraySize = 1; d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R32G32_FLOAT; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; h = g_dev->CreateTexture2D(&d, nullptr, &p.tex);
    }
    D3D11_BUFFER_DESC b{}; b.ByteWidth = sizeof(CB); b.Usage = D3D11_USAGE_DEFAULT; b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (SUCCEEDED(h)) h = g_dev->CreateBuffer(&b, nullptr, &g_cb);
    D3D11_SAMPLER_DESC s{}; s.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.ComparisonFunc = D3D11_COMPARISON_NEVER; s.MaxLOD = D3D11_FLOAT32_MAX;
    if (SUCCEEDED(h)) h = g_dev->CreateSamplerState(&s, &g_smp);
    D3D11_RASTERIZER_DESC r{}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = TRUE;
    if (SUCCEEDED(h)) h = g_dev->CreateRasterizerState(&r, &g_rs);
    for (auto& t : g_tm) {
        D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}; g_dev->CreateQuery(&q, &t.dj);
        q.Query = D3D11_QUERY_TIMESTAMP; g_dev->CreateQuery(&q, &t.a); g_dev->CreateQuery(&q, &t.b);
    }
    if (FAILED(h)) { logf("GPU: setup failed 0x%08x", (unsigned)h); return false; }
    g_failed = false; g_gpuOk = true; logf("GPU: ready"); return true;
}

static ID3D11ShaderResourceView* sampleView(Chain& c, int i, Target& copy, DXGI_FORMAT view, DXGI_FORMAT copyFmt, const char* what) {
    Image& m = c.im[i];
    if (!m.triedSrv) {
        m.triedSrv = true; D3D11_TEXTURE2D_DESC d; m.tex->GetDesc(&d);
        D3D11_SHADER_RESOURCE_VIEW_DESC s{}; s.Format = view; s.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; s.Texture2D.MipLevels = 1;
        if (!(d.BindFlags & D3D11_BIND_SHADER_RESOURCE) || FAILED(g_dev->CreateShaderResourceView(m.tex, &s, &m.srv))) m.srv = nullptr;
        if (i == 0) logf("GPU: %s image format %d bind 0x%x, %s", what, d.Format, d.BindFlags, m.srv ? "sampled directly" : "copied before sampling");
    }
    if (m.srv) return m.srv;
    D3D11_TEXTURE2D_DESC d; m.tex->GetDesc(&d), void();
    D3D11_TEXTURE2D_DESC e{}; if (copy.tex) copy.tex->GetDesc(&e);
    if ((!copy.tex || e.Width != d.Width || e.Height != d.Height) && !makeTarget(copy, d.Width, d.Height, copyFmt, view, false)) return nullptr;
    g_ctx->CopySubresourceRegion(copy.tex, 0, 0, 0, 0, m.tex, 0, nullptr);
    return copy.srv;
}

static void readTimers() {
    for (auto& t : g_tm) if (t.busy) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 a, b;
        if (g_ctx->GetData(t.dj, &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (g_ctx->GetData(t.a, &a, 8, 0) == S_OK && g_ctx->GetData(t.b, &b, 8, 0) == S_OK && !dj.Disjoint) { g_gpuMs += 1000.0 * (double)(b - a) / (double)dj.Frequency; ++g_gpuN; }
        t.busy = false;
    }
}



static void tanBox(const XrFovf& f, float o[4]) {
    o[0] = tanf(f.angleLeft); o[1] = tanf(f.angleUp); o[2] = tanf(f.angleRight) - o[0]; o[3] = tanf(f.angleDown) - o[1];
}

static void readProbes() {
    for (auto& p : g_probe) if (p.busy) {
        D3D11_MAPPED_SUBRESOURCE m; HRESULT h = g_ctx->Map(p.tex, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (h == DXGI_ERROR_WAS_STILL_DRAWING) continue;
        p.busy = false; if (FAILED(h)) continue;
        double v[4]{}; int n[4]{};
        for (int y = 0; y < 64; ++y) { auto* f = (const float*)((const char*)m.pData + y * m.RowPitch); for (int x = 0; x < 384; ++x) if (f[x * 2 + 1] > .5f) { v[x / 96] += f[x * 2]; ++n[x / 96]; } }
        g_ctx->Unmap(p.tex, 0); bool ok = true;
        for (int i = 0; i < 4; ++i) { if (n[i] < 150) ok = false; else v[i] /= n[i]; }
        for (int i = 0; i < World::kLags; ++i) if (!p.have[i]) v[i] = 2 * v[3];    // no such sample: never preferred
        if (ok) g_world.judge(v);
    }
}

// Asks the headset software which part of each eye's image can be seen. Anything odd: no mask, the whole image is drawn.
static bool loadMask(XrSession s, int e, const XrFovf& fov) {
    XrVisibilityMaskKHR m{XR_TYPE_VISIBILITY_MASK_KHR}; auto ask = [&] { return n_GetMask(s, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, e, XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR, &m); };
    XrResult r = ask(); if (XR_FAILED(r)) { logf("MASK: eye %d: request failed (%d)", e, r); return false; }
    if (m.vertexCountOutput < 3 || m.indexCountOutput < 3 || m.vertexCountOutput > 100000 || m.indexCountOutput > 300000) { logf("MASK: eye %d: none given (%u corners, %u indices)", e, m.vertexCountOutput, m.indexCountOutput); return false; }
    std::vector<XrVector2f> v(m.vertexCountOutput), t; std::vector<uint32_t> ix(m.indexCountOutput);
    m.vertexCapacityInput = m.vertexCountOutput; m.vertices = v.data(); m.indexCapacityInput = m.indexCountOutput; m.indices = ix.data();
    r = ask(); if (XR_FAILED(r) || m.vertexCountOutput > v.size() || m.indexCountOutput > ix.size()) { logf("MASK: eye %d: second request failed (%d)", e, r); return false; }
    ix.resize(m.indexCountOutput / 3 * 3); for (uint32_t i : ix) if (i >= m.vertexCountOutput) { logf("MASK: eye %d: bad index", e); return false; }
    // Corners are given one metre ahead, so they are tangents. Turn them into -1..1 across the image, y up.
    float l = tanf(fov.angleLeft), w = tanf(fov.angleRight) - l, d = tanf(fov.angleDown), h = tanf(fov.angleUp) - d;
    XrVector2f a{1e9f, 1e9f}, b{-1e9f, -1e9f};
    for (auto& p : v) { p = {(p.x - l) / w * 2 - 1, (p.y - d) / h * 2 - 1}; if (!isfinite(p.x) || !isfinite(p.y)) { logf("MASK: eye %d: bad corner", e); return false; } }
    for (uint32_t i : ix) { a.x = std::min(a.x, v[i].x); a.y = std::min(a.y, v[i].y); b.x = std::max(b.x, v[i].x); b.y = std::max(b.y, v[i].y); }
    XrVector2f c{(a.x + b.x) / 2, (a.y + b.y) / 2};
    auto cover = [&](float g) {      // share of the image inside, on a coarse grid
        const int N = 200; std::vector<char> hit(N * N); int n = 0;
        for (size_t i = 0; i + 2 < ix.size(); i += 3) {
            XrVector2f q[3]; for (int k = 0; k < 3; ++k) q[k] = {((v[ix[i + k]].x - c.x) * g + c.x + 1) / 2 * N, ((v[ix[i + k]].y - c.y) * g + c.y + 1) / 2 * N};
            float ar = (q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[1].y - q[0].y) * (q[2].x - q[0].x); if (ar == 0) continue;
            auto lo = [&](float x, float y, float z) { return (int)std::max(0.f, std::min({x, y, z, (float)N})); }; auto hi = [&](float x, float y, float z) { return (int)std::min((float)N, std::max({x, y, z, 0.f}) + 1); };
            for (int y = lo(q[0].y, q[1].y, q[2].y); y < hi(q[0].y, q[1].y, q[2].y); ++y) for (int x = lo(q[0].x, q[1].x, q[2].x); x < hi(q[0].x, q[1].x, q[2].x); ++x) {
                bool in = true; for (int k = 0; k < 3; ++k) { auto &A = q[k], &B = q[(k + 1) % 3]; if (((B.x - A.x) * (y + .5f - A.y) - (B.y - A.y) * (x + .5f - A.x)) * ar < 0) in = false; }
                if (in) hit[y * N + x] = 1;
            }
        }
        for (char x : hit) n += x; return (float)n / (N * N);
    };
    float seen = cover(1), drawn = cover(kMaskGrow);
    logf("MASK: eye %d: %d triangles, %.1f%% of the image can be seen, %.1f%% is drawn; spans x %.2f..%.2f y %.2f..%.2f", e, (int)ix.size() / 3, 100 * seen, 100 * drawn, a.x, b.x, a.y, b.y);
    if (seen < .4f) { logf("MASK: eye %d: that is too little to be right, not used", e); return false; }
    if (drawn > .995f) { logf("MASK: eye %d: nothing to skip", e); return false; }
    for (uint32_t i : ix) t.push_back({(v[i].x - c.x) * kMaskGrow + c.x, (v[i].y - c.y) * kMaskGrow + c.y});
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = (UINT)(t.size() * 8); bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_SHADER_RESOURCE; bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bd.StructureByteStride = 8;
    D3D11_SUBRESOURCE_DATA sd{t.data()}; if (FAILED(g_dev->CreateBuffer(&bd, &sd, &g_mask[e].buf)) || FAILED(g_dev->CreateShaderResourceView(g_mask[e].buf, nullptr, &g_mask[e].srv))) return false;
    g_mask[e].n = (UINT)t.size(); return true;
}
// Before each frame: get the mask if it is new or changed. Returns whether to use it.
static bool updateMask(XrSession s, const Frame* f) {
    if (!n_GetMask || !g_cfg.mask) return false;
    auto far_ = [](float a, float b) { return fabsf(a - b) > 1e-3f; };
    for (int e = 0; e < 2; ++e) { const XrFovf &a = g_maskFov[e], &b = f->orig[e]; if (far_(a.angleLeft, b.angleLeft) || far_(a.angleRight, b.angleRight) || far_(a.angleUp, b.angleUp) || far_(a.angleDown, b.angleDown)) { g_maskAsk = 1; g_maskTries = 0; } }
    if (g_maskWait > 0 && --g_maskWait == 0) g_maskAsk = 1;
    if (InterlockedExchange(&g_maskAsk, 0)) {
        dropMask(); g_maskWas = false; bool ok = true; for (int e = 0; e < 2; ++e) { g_maskFov[e] = f->orig[e]; ok &= loadMask(s, e, f->orig[e]); }
        if (!ok) { dropMask(); g_maskWait = ++g_maskTries < 5 ? 100 : 0; } else g_maskWait = 0;     // some headsets only know it a little later
    }
    return g_mask[0].n && g_mask[1].n;
}

// Returns 0 on success, otherwise an index into kWhy.
static int resolve(XrSession ses, const XrCompositionLayerProjection* pr, const Frame* f) {
    if (!f || !f->located) return 1;
    for (int e = 0; e < 2; ++e) if (!sameFov(pr->views[e].fov, f->jit[e])) return 2;
    const XrCompositionLayerDepthInfoKHR* di[2]{};
    for (int e = 0; e < 2; ++e) for (auto* b = (const XrBaseInStructure*)pr->views[e].next; b; b = b->next)
        if (b->type == XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR) di[e] = (const XrCompositionLayerDepthInfoKHR*)b;
    if (!di[0] || !di[1]) return 4;
    XrSwapchain cs = pr->views[0].subImage.swapchain, ds = di[0]->subImage.swapchain;
    if (pr->views[1].subImage.swapchain != cs || di[1]->subImage.swapchain != ds || pr->views[0].subImage.imageArrayIndex || pr->views[1].subImage.imageArrayIndex) return 3;
    auto ic = g_chains.find(cs), id = g_chains.find(ds);
    if (ic == g_chains.end() || id == g_chains.end()) return 3;
    Chain &C = ic->second, &D = id->second;
    if (C.held < 0 || D.held < 0) return 5;
    if (C.held >= (int)C.im.size() || D.held >= (int)D.im.size()) return 3;
    if (C.ci.arraySize != 1 || C.ci.sampleCount != 1 || D.ci.sampleCount != 1 || D.ci.arraySize != 1 || D.ci.format != DXGI_FORMAT_D32_FLOAT) return 3;
    if (!gpuInit()) return 6;
    bool useMask = updateMask(ses, f);

    g_mt->Enter();
    int why = 0; ID3DDeviceContextState* old = nullptr; g_ctx1->SwapDeviceContextState(g_state, &old);
    do {
        DXGI_FORMAT cf = (DXGI_FORMAT)C.ci.format; Image& out = C.im[C.held];
        if (!out.rtv) {
            D3D11_RENDER_TARGET_VIEW_DESC r{}; r.Format = cf; r.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            if (FAILED(g_dev->CreateRenderTargetView(out.tex, &r, &out.rtv))) { why = 6; break; }
        }
        ID3D11ShaderResourceView* cv = sampleView(C, C.held, g_colCopy, cf, cf, "colour");
        ID3D11ShaderResourceView* dv = sampleView(D, D.held, g_depCopy, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_TYPELESS, "depth");
        if (!cv || !dv) { why = 6; break; }
        if (g_hw != C.ci.width || g_hh != C.ci.height) {
            g_hw = C.ci.width; g_hh = C.ci.height; g_prev.ok = false; g_maskWas = false; dropTarget(g_mark); for (auto& t : g_border) dropTarget(t); g_borderBad = false;
            if (!makeTarget(g_hist[0], g_hw, g_hh, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
                !makeTarget(g_hist[1], g_hw, g_hh, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, true)) { logf("GPU: history allocation failed"); g_hw = 0; why = 6; break; }
            logf("GPU: history %ux%u, %.0f MB", g_hw, g_hh, 2.0 * g_hw * g_hh * 8 / 1048576);
        }
        if (useMask != g_maskWas) {
            g_maskWas = useMask; g_prev.ok = false; const float never[4] = {0, 0, 0, kNever};      // skipped pixels must never be used as history
            if (useMask) for (auto& h : g_hist) g_ctx->ClearRenderTargetView(h.rtv, never);
        }
        Timer* tm = nullptr; for (auto& t : g_tm) if (!t.busy && t.dj && t.a && t.b) { tm = &t; break; }
        if (tm) { g_ctx->Begin(tm->dj); g_ctx->End(tm->a); }

        bool hist = g_prev.ok && g_prev.space == pr->space;
        LARGE_INTEGER w0, w1, wf; QueryPerformanceCounter(&w0);
        Rt D[World::kLags]; bool dok[World::kLags]; if (!g_cfg.world) g_world.reset();
        bool plug = false; if (g_cfg.world) { g_world.outside = g_cfg.outside != 0; g_world.frame(pr->views[0].pose, pr->views[1].pose, f->seq, D, dok); plug = true; if (g_world.cut) hist = false; }
        int lag = g_world.lag; bool useW = plug && hist && dok[lag] && g_world.trusted, measure = plug && hist && (dok[0] || dok[1] || dok[2]) && World::moving(D[dok[lag] ? lag : dok[1] ? 1 : dok[0] ? 0 : 2]);
        if (useW) ++g_statWorld;
        float wR = g_world.radius < 5 ? 5 : g_world.radius > 80 ? 80 : g_world.radius;
        CB cb[2]{}; float W[2][4][3][4]{}, gnd[3]{}, acf0[4]{}; if (plug) g_world.ground(gnd);
        for (int e = 0; e < 2; ++e) {
            const XrPosef &p = pr->views[e].pose, &q = hist ? g_prev.pose[e] : p; CB& c = cb[e];
            float A[3][3], B[3][3]; quatRows(p.orientation, A); quatRows(q.orientation, B);
            float t[3] = {p.position.x - q.position.x, p.position.y - q.position.y, p.position.z - q.position.z};
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) c.M[i][j] = B[0][i] * A[0][j] + B[1][i] * A[1][j] + B[2][i] * A[2][j];
                c.M[i][3] = B[0][i] * t[0] + B[1][i] * t[1] + B[2][i] * t[2];
            }
            memcpy(c.W, c.M, sizeof c.M); memcpy(W[e][3], c.M, sizeof c.M);
            if (plug && hist) {
                auto rt = [](const XrPosef& x) { return fromQuat(x.orientation.x, x.orientation.y, x.orientation.z, x.orientation.w, x.position.x, x.position.y, x.position.z); };
                Rt H = rt(p), Q = inv(rt(q));
                for (int k = 0; k < World::kLags; ++k) if (dok[k]) { Rt m = mul(Q, mul(D[k], H)); for (int i = 0; i < 3; ++i) { for (int j = 0; j < 3; ++j) W[e][k][i][j] = (float)m.R[i][j]; W[e][k][i][3] = (float)m.t[i]; } }
                if (useW) memcpy(c.W, W[e][lag], sizeof c.W);
                if (g_world.external && dok[lag]) {      // outside view: the aircraft moves too
                    Rt m = mul(Q, mul(g_world.X[lag], H)), i = inv(H); for (int a = 0; a < 3; ++a) { for (int b = 0; b < 3; ++b) c.X[a][b] = (float)m.R[a][b]; c.X[a][3] = (float)m.t[a]; }
                    float size = g_world.radius + 1; size = size < 4 ? 4 : size > 90 ? 90 : size; const double* o = g_world.mid[lag];
                    float at[4] = {0, 0, 0, size}; for (int a = 0; a < 3; ++a) at[a] = (float)(i.t[a] + i.R[a][0] * o[0] + i.R[a][1] * o[1] + i.R[a][2] * o[2]);
                    if (useW) memcpy(c.acf, at, sizeof at); if (e == 0) memcpy(acf0, at, sizeof at);
                }
            }
            c.wprm[0] = useW ? 1.f : 0.f; c.wprm[1] = 1 / (1.5f * wR); c.wprm[2] = 1 / 1.3f;
            for (int i = 0; i < 3; ++i) c.gnd[i] = A[0][i] * gnd[0] + A[1][i] * gnd[1] + A[2][i] * gnd[2];    // headset -> eye axes
            c.gnd[3] = g_cfg.glass && hist ? 1.f : 0.f; c.jit[0] = f->ox; c.jit[1] = -f->oy; c.jit[2] = (float)g_cfg.detail;
            for (int i = 0; i < 4; ++i) c.pic[i] = g_cfg.pic[i]; c.pic2[0] = g_cfg.pic[4]; for (int i = 0; i < 5; ++i) { float x = g_cfg.pic[i], y = g_cfg.picOut[i] > 1 ? x : g_cfg.picOut[i]; if (x != 0 || y != 0) c.pic2[1] = 1; if (x != y) c.picB2[1] = 1; (i < 4 ? c.picB[i] : c.picB2[0]) = y; } c.pic2[2] = (float)(f->idx % 64);
            tanBox(f->orig[e], c.cur); tanBox(hist ? g_prev.fov[e] : f->orig[e], c.prev);
            const XrRect2Di &r = pr->views[e].subImage.imageRect, &d = di[e]->subImage.imageRect;
            c.rect[0] = (float)r.offset.x; c.rect[1] = (float)r.offset.y; c.rect[2] = (float)r.extent.width; c.rect[3] = (float)r.extent.height;
            c.dep[0] = (float)d.offset.x; c.dep[1] = (float)d.offset.y; c.dep[2] = (float)d.extent.width; c.dep[3] = (float)d.extent.height;
            // 1/z is linear in depth: nearZ at minDepth, farZ at maxDepth (X-Plane swaps them: reversed Z).
            float in = isinf(di[e]->nearZ) ? 0 : 1 / di[e]->nearZ, fr = isinf(di[e]->farZ) ? 0 : 1 / di[e]->farZ, sp = di[e]->maxDepth - di[e]->minDepth;
            c.depK[1] = (fr - in) / (sp ? sp : 1); c.depK[0] = in - di[e]->minDepth * c.depK[1];
            c.prm[0] = g_cfg.blend; c.prm[1] = g_cfg.clip; c.prm[2] = g_cfg.sharp; c.jit[3] = g_cfg.sharpOut < 0 ? g_cfg.sharp : g_cfg.sharpOut; c.pic2[3] = g_cfg.debug == 5; c.prm[3] = hist ? 0.f : 1.f;
            c.misc[0] = 1.f / g_hw; c.misc[1] = 1.f / g_hh; c.misc[2] = g_cfg.debug > 3 ? 0.f : (float)g_cfg.debug; c.misc[3] = g_cfg.moving * (g_cfg.detail ? 1.4f : 1.f);
        }
        QueryPerformanceCounter(&w1); QueryPerformanceFrequency(&wf); g_worldMs += 1000. * (w1.QuadPart - w0.QuadPart) / wf.QuadPart;
        ID3D11ShaderResourceView* none[5]{};
        bool mark = (g_cfg.debug == 2 || g_cfg.debug == 3) && (g_mark.tex || makeTarget(g_mark, g_hw, g_hh, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, true));
        if (!mark) { if (g_cfg.debug < 2) dropTarget(g_mark); else for (auto& c : cb) c.misc[2] = 0; }
        bool border = cb[0].picB2[1] > 0;
        if (!border) { if (g_border[0].tex && ++g_borderIdle > 1000) for (auto& t : g_border) dropTarget(t); }
        else {
            g_borderIdle = 0;
            if (!g_border[0].tex && !g_borderBad) {
                const float zero[4]{}; for (auto& t : g_border) if (!g_borderBad) { if (makeTarget(t, g_hw, g_hh, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, true)) g_ctx->ClearRenderTargetView(t.rtv, zero); else g_borderBad = true; }
                if (g_borderBad) { for (auto& t : g_border) dropTarget(t); logf("GPU: no memory for the cockpit border, using the simple one"); } else logf("GPU: separate pictures, border %.0f MB", 2.0 * g_hw * g_hh / 1048576);
            }
            border = g_border[0].tex != nullptr; if (border) for (auto& c : cb) c.picB2[1] = 2;
        }
        g_ctx->ClearState();
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_ctx->VSSetShader(g_vs, nullptr, 0); g_ctx->RSSetState(g_rs); g_ctx->PSSetSamplers(0, 1, &g_smp); g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
        auto pass = [&](ID3D11PixelShader* ps, ID3D11RenderTargetView* rt, ID3D11RenderTargetView* rt2 = nullptr, ID3D11RenderTargetView* rt3 = nullptr) {
            g_ctx->PSSetShader(ps, nullptr, 0); ID3D11RenderTargetView* all[3] = {rt, rt2, rt3}; g_ctx->OMSetRenderTargets(rt3 ? 3 : rt2 ? 2 : 1, all, nullptr);
            for (int e = 0; e < 2; ++e) {
                g_ctx->UpdateSubresource(g_cb, 0, nullptr, &cb[e], 0, 0);
                D3D11_VIEWPORT v{cb[e].rect[0], cb[e].rect[1], cb[e].rect[2], cb[e].rect[3], 0, 1}; g_ctx->RSSetViewports(1, &v);
                if (useMask) { g_ctx->VSSetShader(g_vsM, nullptr, 0); g_ctx->VSSetShaderResources(0, 1, &g_mask[e].srv); g_ctx->Draw(g_mask[e].n, 0); }
                else g_ctx->Draw(3, 0);
            }
        };
        int nw = g_cur ^ 1;
        ID3D11ShaderResourceView* in1[3] = {cv, dv, g_hist[g_cur].srv}; g_ctx->PSSetShaderResources(0, 3, in1);
        Probe* pb = nullptr; if (measure) for (auto& p : g_probe) if (!p.busy) { pb = &p; break; }
        if (pb) {
            g_ctx->PSSetShader(g_psM, nullptr, 0); g_ctx->OMSetRenderTargets(1, &g_meas.rtv, nullptr);
            for (int k = 0; k < 4; ++k) {
                if (k < World::kLags && !dok[k]) memcpy(W[0][k], W[0][3], sizeof W[0][3]);
                CB m = cb[0]; memcpy(m.W, W[0][k], sizeof m.W); memcpy(m.acf, acf0, sizeof acf0); m.wprm[3] = 96.f * k; g_ctx->UpdateSubresource(g_cb, 0, nullptr, &m, 0, 0);
                D3D11_VIEWPORT v{96.f * k, 0, 96, 64, 0, 1}; g_ctx->RSSetViewports(1, &v); g_ctx->Draw(3, 0);
            }
            g_ctx->CopyResource(pb->tex, g_meas.tex); pb->busy = true; for (int k = 0; k < World::kLags; ++k) pb->have[k] = dok[k];
        }
        if (border) g_ctx->PSSetShaderResources(4, 1, &g_border[g_cur].srv);
        pass(border ? g_psRA : g_psR, g_hist[nw].rtv, mark ? g_mark.rtv : nullptr, border ? g_border[nw].rtv : nullptr);
        g_ctx->PSSetShaderResources(0, 5, none);
        ID3D11RenderTargetView* noRt = nullptr; g_ctx->OMSetRenderTargets(1, &noRt, nullptr);
        ID3D11ShaderResourceView* in2[4] = {nullptr, nullptr, g_hist[nw].srv, mark ? g_mark.srv : nullptr}; g_ctx->PSSetShaderResources(0, 4, in2); if (border) g_ctx->PSSetShaderResources(4, 1, &g_border[nw].srv);
        if (useMask && g_cfg.debug == 4) { const float pink[4] = {1, 0, 1, 1}; g_ctx->ClearRenderTargetView(out.rtv, pink); }     // debug 4: what is skipped
        pass(g_psS, out.rtv);
        g_ctx->ClearState(); g_cur = nw;
        if (tm) { g_ctx->End(tm->b); g_ctx->End(tm->dj); tm->busy = true; }
        for (int e = 0; e < 2; ++e) { g_prev.pose[e] = pr->views[e].pose; g_prev.fov[e] = f->orig[e]; }
        g_prev.space = pr->space; g_prev.ok = true;
    } while (0);
    g_ctx1->SwapDeviceContextState(old, nullptr); drop(old);
    readTimers(); readProbes();
    g_mt->Leave();
    return why;
}

// ---------------------------------------------------------------- hooks
static void stats(bool force);
static XrResult flushHeld(XrSwapchain sc, Chain& c) {
    if (c.held < 0) return XR_SUCCESS;
    c.held = -1; XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XrResult r = n_Release(sc, &ri); if (XR_FAILED(r)) logf("deferred release failed: %d", r);
    return r;
}
static void dropChain(Chain& c) { for (auto& m : c.im) { drop(m.srv); drop(m.rtv); } c.im.clear(); }

static XrResult XRAPI_CALL h_CreateSession(XrInstance i, const XrSessionCreateInfo* ci, XrSession* s) {
    XrResult r = n_CreateSession(i, ci, s);
    if (XR_FAILED(r)) { logf("xrCreateSession failed: %d", r); return r; }
    std::lock_guard<std::recursive_mutex> l(g_mx);
    for (auto* b = (const XrBaseInStructure*)ci->next; b; b = b->next) if (b->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR) {
        gpuShutdown(); g_dev = ((const XrGraphicsBindingD3D11KHR*)b)->device; g_dev->AddRef(); g_dev->GetImmediateContext(&g_ctx);
    }
    PFN_xrGetInstanceProperties ip = nullptr; PFN_xrGetSystemProperties sp = nullptr; XrInstanceProperties a{XR_TYPE_INSTANCE_PROPERTIES}; XrSystemProperties b{XR_TYPE_SYSTEM_PROPERTIES};
    if (XR_SUCCEEDED(n_gipa(i, "xrGetInstanceProperties", (PFN_xrVoidFunction*)&ip)) && ip && XR_SUCCEEDED(ip(i, &a))) logf("HEADSET SOFTWARE: %s %u.%u.%u", a.runtimeName, (unsigned)XR_VERSION_MAJOR(a.runtimeVersion), (unsigned)XR_VERSION_MINOR(a.runtimeVersion), (unsigned)XR_VERSION_PATCH(a.runtimeVersion));
    if (XR_SUCCEEDED(n_gipa(i, "xrGetSystemProperties", (PFN_xrVoidFunction*)&sp)) && sp && XR_SUCCEEDED(sp(i, ci->systemId, &b))) logf("HEADSET: %s", b.systemName);
    IDXGIDevice* xd = nullptr; IDXGIAdapter* ad = nullptr; DXGI_ADAPTER_DESC de; LARGE_INTEGER dv{};
    if (g_dev && SUCCEEDED(g_dev->QueryInterface(&xd)) && SUCCEEDED(xd->GetAdapter(&ad)) && SUCCEEDED(ad->GetDesc(&de))) { ad->CheckInterfaceSupport(__uuidof(IDXGIDevice), &dv); logf("GRAPHICS CARD: %ls, %llu MB, driver %u.%u.%u.%u", de.Description, (unsigned long long)de.DedicatedVideoMemory >> 20, HIWORD(dv.HighPart), LOWORD(dv.HighPart), HIWORD(dv.LowPart), LOWORD(dv.LowPart)); }
    drop(ad); drop(xd);
    logf(g_dev ? "SESSION: D3D11" : "SESSION: not D3D11, TAA cannot run");
    QueryPerformanceCounter(&g_statT0);
    return r;
}
static XrResult XRAPI_CALL h_DestroySession(XrSession s) {
    {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        for (auto& c : g_chains) { flushHeld(c.first, c.second); dropChain(c.second); }
        g_chains.clear(); g_eyeSc = g_depSc = XR_NULL_HANDLE; stats(true); gpuShutdown(); logf("SESSION destroyed");
    }
    return n_DestroySession(s);
}
static XrResult XRAPI_CALL h_CreateSwapchain(XrSession s, const XrSwapchainCreateInfo* ci, XrSwapchain* sc) {
    XrSwapchainCreateInfo c = *ci; c.usageFlags |= XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    XrResult r = n_CreateSwapchain(s, &c, sc);
    if (XR_FAILED(r)) r = n_CreateSwapchain(s, ci, sc);
    if (XR_SUCCEEDED(r)) {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        Chain k; k.ci = *ci; k.ci.next = nullptr; g_chains[*sc] = k;
        logf("SWAPCHAIN %p: %ux%u layers=%u samples=%u format=%lld", (void*)*sc, ci->width, ci->height, ci->arraySize, ci->sampleCount, (long long)ci->format);
    }
    return r;
}
static XrResult XRAPI_CALL h_DestroySwapchain(XrSwapchain sc) {
    {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        auto it = g_chains.find(sc);
        if (it != g_chains.end()) { flushHeld(sc, it->second); dropChain(it->second); g_chains.erase(it); }
        if (sc == g_eyeSc) g_eyeSc = XR_NULL_HANDLE; if (sc == g_depSc) g_depSc = XR_NULL_HANDLE; g_prev.ok = false;
    }
    return n_DestroySwapchain(sc);
}
static XrResult XRAPI_CALL h_EnumImages(XrSwapchain sc, uint32_t cap, uint32_t* cnt, XrSwapchainImageBaseHeader* im) {
    XrResult r = n_EnumImages(sc, cap, cnt, im);
    if (XR_SUCCEEDED(r) && cap && im && im->type == XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR) {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        auto it = g_chains.find(sc);
        if (it != g_chains.end()) {
            dropChain(it->second);
            for (uint32_t i = 0; i < *cnt; ++i) { Image m; m.tex = ((XrSwapchainImageD3D11KHR*)im)[i].texture; it->second.im.push_back(m); }
        }
    }
    return r;
}
static XrResult XRAPI_CALL h_Acquire(XrSwapchain sc, const XrSwapchainImageAcquireInfo* ai, uint32_t* idx) {
    std::lock_guard<std::recursive_mutex> l(g_mx);
    auto it = g_chains.find(sc); if (it != g_chains.end()) flushHeld(sc, it->second);
    XrResult r = n_Acquire(sc, ai, idx);
    if (XR_SUCCEEDED(r) && it != g_chains.end()) it->second.acquired.push_back(*idx);
    return r;
}
static XrResult XRAPI_CALL h_Release(XrSwapchain sc, const XrSwapchainImageReleaseInfo* ri) {
    std::lock_guard<std::recursive_mutex> l(g_mx);
    auto it = g_chains.find(sc);
    if (it != g_chains.end() && !it->second.acquired.empty()) {
        Chain& c = it->second; int i = (int)c.acquired.front(); c.acquired.pop_front();
        if ((g_active || g_frames[(g_next - 1) % 64].taa) && c.acquired.empty() && (sc == g_eyeSc || sc == g_depSc)) { flushHeld(sc, c); c.held = i; return XR_SUCCESS; }
    }
    return n_Release(sc, ri);
}
static XrResult XRAPI_CALL h_WaitFrame(XrSession s, const XrFrameWaitInfo* wi, XrFrameState* fs) {
    XrResult r = n_WaitFrame(s, wi, fs);
    if (XR_SUCCEEDED(r)) {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        uint64_t i = g_next++; Frame f; f.time = fs->predictedDisplayTime; f.idx = i;
        f.taa = g_active && !g_failed && g_eyeSc != XR_NULL_HANDLE && g_depSc != XR_NULL_HANDLE;
        if (f.taa) { uint32_t k = (uint32_t)(i % 16) + 1; f.ox = (halton(k, 2) - .5f) * g_cfg.jitter; f.oy = (halton(k, 3) - .5f) * g_cfg.jitter; }
        g_frames[i % 64] = f;
    }
    return r;
}
static Frame* findFrame(XrTime t, XrDuration tol) {
    Frame* best = nullptr; XrDuration bd = tol + 1;
    for (uint64_t k = 1; k <= 16 && k < g_next; ++k) {
        Frame& f = g_frames[(g_next - k) % 64]; XrDuration d = f.time > t ? f.time - t : t - f.time;
        if (f.idx == g_next - k && d < bd) { bd = d; best = &f; }
    }
    return best;
}
static XrResult XRAPI_CALL h_LocateViews(XrSession s, const XrViewLocateInfo* li, XrViewState* vs, uint32_t cap, uint32_t* cnt, XrView* v) {
    XrResult r = n_LocateViews(s, li, vs, cap, cnt, v);
    if (XR_SUCCEEDED(r) && cap && v && cnt && *cnt == 2) {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        Frame* f = findFrame(li->displayTime, 50000000);
        if (f && f->taa) {
            if (!f->located) f->seq = g_world.count();
            f->located = true;
            for (int i = 0; i < 2; ++i) { f->orig[i] = v[i].fov; v[i].fov = shiftFov(f->orig[i], f->ox, f->oy); f->jit[i] = v[i].fov; }
        }
    }
    return r;
}

static void setActive(bool on, const char* who) {
    g_active = on; g_prev.ok = false; MessageBeep(on ? MB_ICONASTERISK : MB_ICONHAND); logf("%s: TAA %s", who, on ? "ON" : "OFF");
}

// ---- automatic comparison: TAA on for N seconds, off for N seconds, repeated.
// Each period is compared with the average of its two neighbours, so slow drift
// (loading, weather, traffic) cancels. The start of each period is not counted.
struct Period { bool on; double ms; };
static double g_autoSec = 0; static std::vector<Period> g_periods;
static LARGE_INTEGER g_pT0{}; static int g_pFrames = 0; static bool g_pCounting = false;
static void autoSummary() {
    std::vector<double> d; double on = 0, off = 0; int n1 = 0, n0 = 0;
    auto usable = [](const Period& p) { return p.ms > 1000.0 / 85; };   // at the headset's limit nothing can be compared
    for (size_t i = 0; i < g_periods.size(); ++i) {
        const Period& p = g_periods[i]; if (!usable(p)) continue;
        if (p.on) { on += p.ms; ++n1; } else { off += p.ms; ++n0; }
        if (i == 0 || i + 1 >= g_periods.size() || !usable(g_periods[i - 1]) || !usable(g_periods[i + 1])) continue;
        double nb = (g_periods[i - 1].ms + g_periods[i + 1].ms) / 2;
        if (fabs(g_periods[i - 1].ms - g_periods[i + 1].ms) > .15 * nb || fabs(p.ms - nb) > .3 * nb) continue;   // scene changed
        d.push_back(p.on ? p.ms - nb : nb - p.ms);
    }
    if (d.size() < 3) { logf("COMPARISON: only %d usable comparisons, too few to judge", (int)d.size()); return; }
    std::sort(d.begin(), d.end());
    double med = d.size() % 2 ? d[d.size() / 2] : (d[d.size() / 2 - 1] + d[d.size() / 2]) / 2;
    logf("COMPARISON: average %.1f fps with TAA, %.1f fps without. TAA adds %.2f ms per frame (median of %d, range %.2f to %.2f)",
         1000 * n1 / on, 1000 * n0 / off, med, (int)d.size(), d.front(), d.back());
}
static void autoTest() {
    if (g_autoSec <= 0) return;
    LARGE_INTEGER t, q; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&q);
    if (!g_pT0.QuadPart) { g_pT0 = t; return; }
    double s = (double)(t.QuadPart - g_pT0.QuadPart) / q.QuadPart;
    if (!g_pCounting) { if (s >= g_autoSec * .15) { g_pCounting = true; g_pT0 = t; g_pFrames = 0; } return; }
    ++g_pFrames;
    if (s < g_autoSec * .85) return;
    g_periods.push_back({g_active, 1000 * s / g_pFrames});
    logf("PERIOD %d: TAA %s, %.1f fps (%.2f ms)", (int)g_periods.size(), g_active ? "on" : "off", g_pFrames / s, 1000 * s / g_pFrames);
    g_pCounting = false; g_pT0 = t; setActive(!g_active, "AUTO");
}

// In menus and loading screens X-Plane stops calling the plugin, so its counter stands still: the picture controls are off there, and fade in again afterwards.
static void pullPicture(bool frame) {
    TaaShare* h = g_world.sh; if (!h || !h->picOn) return; static LONG64 last = 0; static int still = 0; static float part = 0;
    if (frame) { LONG64 n = h->count; if (n != last) { last = n; still = 0; } else if (still < 10) ++still; part = !n || still >= 10 ? 0.f : part < .95f ? part + .05f : 1.f; }
    for (int i = 0; i < 5; ++i) { g_cfg.pic[i] = h->pic[i] * part; g_cfg.picOut[i] = h->picOut[i] * part; }
}
static void menuRequests() {
    TaaShare* h = g_world.sh; if (!h) return;
    if (LONG a = InterlockedExchange(&h->wantActive, 0)) if ((a == 2) != g_active) setActive(a == 2, "MENU");
    if (LONG v = InterlockedExchange(&h->wantSharpOut, 0)) { g_cfg.sharpOut = (v - 1) / 1000.f; }
    if (LONG v = InterlockedExchange(&h->wantSharp, 0)) { g_cfg.sharp = (v - 1) / 1000.f; }
    pullPicture(true);
    h->active = g_active ? 2 : 1; h->noDepth = g_depSc == XR_NULL_HANDLE;
}
static void hotkeys() {
    static bool was = false;
    bool on = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState(VK_F9) & 0x8000);
    if (on && !was) {
        if (g_autoSec > 0) { autoSummary(); g_autoSec = 0; logf("AUTO: stopped by hotkey"); }
        setActive(!g_active, "HOTKEY");
    }
    was = on;
}
static void stats(bool force) {
    LARGE_INTEGER t, q; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&q);
    double s = (double)(t.QuadPart - g_statT0.QuadPart) / q.QuadPart;
    if (s < 10 && !force) return;
    if (g_statFrames) {
        logf("STATS: %.1f fps, TAA on %.0f%% of frames, TAA GPU cost %.2f ms%s", g_statFrames / s, 100.0 * g_statTaa / g_statFrames, g_gpuN ? g_gpuMs / g_gpuN : 0.0, g_maskWas ? ", visible area only" : "");
        if (g_statTaa && g_world.count()) logf("   WORLD: aircraft movement used on %.0f%% of frames, timing %+d, mismatch %.4f (older %.4f, same %.4f, newer %.4f, ignoring movement %.4f, %d checks), seat fit %.4f rad %.3f m mode %d, CPU %.3f ms",
            100.0 * g_statWorld / g_statTaa, g_world.lag - 1, g_world.score[g_world.lag], g_world.score[0], g_world.score[1], g_world.score[2], g_world.score[3], g_world.measured, g_world.resRot, g_world.resPos, g_world.combo, g_worldMs / g_statTaa);
        if (g_statTaa && g_world.external && g_world.bare >= 0 && g_world.rig[g_world.lag][g_world.bare].seen) { const Rig &r = g_world.rig[g_world.lag][g_world.bare], &o = g_world.rig[g_world.lag][1 - g_world.bare]; logf("   OUTSIDE: camera values %s head (%.5f, other way %.5f), camera guess %d, errors %.5f %.5f %.5f %.5f %.5f %.5f %.5f%s", g_world.bare ? "without" : "with", r.err[r.best], o.err[o.best], r.best, r.err[0], r.err[1], r.err[2], r.err[3], r.err[4], r.err[5], r.err[6], g_world.trusted ? "" : ", not used: doesn't match the picture"); }
        if (g_statTaa && !g_world.count()) logf("   WORLD: no data from the motion plugin");
        for (int i = 1; i < 7; ++i) if (g_skipWhy[i]) logf("   skipped %llu: %s", (unsigned long long)g_skipWhy[i], kWhy[i]);
    }
    memset(g_skipWhy, 0, sizeof g_skipWhy); g_statFrames = g_statTaa = g_statWorld = 0; g_worldMs = 0; g_gpuMs = 0; g_gpuN = 0; g_statT0 = t;
}

static XrResult XRAPI_CALL h_EndFrame(XrSession s, const XrFrameEndInfo* ei) {
    XrFrameEndInfo e2 = *ei; std::vector<const XrCompositionLayerBaseHeader*> layers;
    XrCompositionLayerProjection p2; std::vector<XrCompositionLayerProjectionView> views;
    {
        std::lock_guard<std::recursive_mutex> l(g_mx);
        const XrCompositionLayerProjection* pr = nullptr; uint32_t at = 0;
        for (uint32_t i = 0; i < ei->layerCount && ei->layers; ++i)
            if (ei->layers[i] && ei->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) { pr = (const XrCompositionLayerProjection*)ei->layers[i]; at = i; break; }
        if (pr && pr->viewCount == 2 && pr->views) {
            ++g_statFrames; Frame* f = findFrame(ei->displayTime, 0);
            bool ours = f && f->taa, done = false;
            {
                int why = ours ? resolve(s, pr, f) : 0;
                if (why) ++g_skipWhy[why]; else if (ours) { done = true; ++g_statTaa; if (g_world.sh) InterlockedIncrement64(&g_world.sh->frames); }
                if (!done) g_prev.ok = false;
                // Resolved images sit on the unshifted grid, so they go out with the unshifted FOV. Depth was
                // only requested for our use and is removed; X-Plane does not normally submit it here.
                p2 = *pr; views.assign(pr->views, pr->views + 2); p2.views = views.data();
                for (int e = 0; e < 2; ++e) {
                    if (done) views[e].fov = f->orig[e];
                    auto* n = (const XrBaseInStructure*)views[e].next;
                    if (!g_keepDepth && n && n->type == XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR) views[e].next = n->next;
                }
                layers.assign(ei->layers, ei->layers + ei->layerCount); layers[at] = (const XrCompositionLayerBaseHeader*)&p2; e2.layers = layers.data();
            }
            const XrSwapchainSubImage& si = pr->views[0].subImage;
            g_eyeSc = si.swapchain; g_depSc = XR_NULL_HANDLE;
            if (si.imageRect.extent.width > 0 && si.imageRect.extent.height > 0) { g_w = (float)si.imageRect.extent.width; g_h = (float)si.imageRect.extent.height; }
            for (auto* b = (const XrBaseInStructure*)pr->views[0].next; b; b = b->next)
                if (b->type == XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR) g_depSc = ((const XrCompositionLayerDepthInfoKHR*)b)->subImage.swapchain;
            static bool warned = false;
            if (!warned && g_depSc == XR_NULL_HANDLE) { warned = true; logf("WARNING: X-Plane sent no depth. Turn on Enable Depth Reprojection in X-Plane's VR graphics settings. If it is on already, another OpenXR layer may be removing the depth."); }
        }
        for (auto& c : g_chains) flushHeld(c.first, c.second);
        hotkeys(); menuRequests(); autoTest(); if (++g_endCount % 30 == 0) { int was = g_cfg.enabled; loadCfg(); pullPicture(false); if (g_cfg.enabled != was) g_active = g_cfg.enabled != 0; }
        stats(false);
    }
    return n_EndFrame(s, &e2);
}
static XrResult XRAPI_CALL h_PollEvent(XrInstance i, XrEventDataBuffer* ev) {
    XrResult r = n_PollEvent(i, ev);
    if (r == XR_SUCCESS && ev && ev->type == XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR) InterlockedExchange(&g_maskAsk, 1);
    return r;
}
static XrResult XRAPI_CALL h_DestroyInstance(XrInstance i) { stats(true); if (g_autoSec > 0) autoSummary(); logf("INSTANCE destroyed"); return n_DestroyInstance(i); }

static XrResult XRAPI_CALL h_gipa(XrInstance inst, const char* name, PFN_xrVoidFunction* fn) {
    struct E { const char* n; PFN_xrVoidFunction h; };
    static const E t[] = {
        {"xrGetInstanceProcAddr", (PFN_xrVoidFunction)h_gipa}, {"xrDestroyInstance", (PFN_xrVoidFunction)h_DestroyInstance},
        {"xrCreateSession", (PFN_xrVoidFunction)h_CreateSession}, {"xrDestroySession", (PFN_xrVoidFunction)h_DestroySession},
        {"xrCreateSwapchain", (PFN_xrVoidFunction)h_CreateSwapchain}, {"xrDestroySwapchain", (PFN_xrVoidFunction)h_DestroySwapchain},
        {"xrEnumerateSwapchainImages", (PFN_xrVoidFunction)h_EnumImages}, {"xrAcquireSwapchainImage", (PFN_xrVoidFunction)h_Acquire},
        {"xrReleaseSwapchainImage", (PFN_xrVoidFunction)h_Release}, {"xrWaitFrame", (PFN_xrVoidFunction)h_WaitFrame},
        {"xrLocateViews", (PFN_xrVoidFunction)h_LocateViews}, {"xrEndFrame", (PFN_xrVoidFunction)h_EndFrame}};
    if (!name || !fn) return XR_ERROR_VALIDATION_FAILURE;
    if (inst != XR_NULL_HANDLE && n_PollEvent && !strcmp(name, "xrPollEvent")) { *fn = (PFN_xrVoidFunction)h_PollEvent; return XR_SUCCESS; }
    if (inst != XR_NULL_HANDLE) for (auto& e : t) if (!strcmp(e.n, name)) { *fn = e.h; return XR_SUCCESS; }
    return n_gipa ? n_gipa(inst, name, fn) : XR_ERROR_HANDLE_INVALID;
}
static XrResult XRAPI_CALL layerCreateInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* li, XrInstance* inst) {
    if (!li || !li->nextInfo || strcmp(li->nextInfo->layerName, kLayerName)) return XR_ERROR_INITIALIZATION_FAILED;
    XrApiLayerCreateInfo next = *li; next.nextInfo = li->nextInfo->next;
    // Ask for the visible-area extension too; if the headset software doesn't have it, start exactly as X-Plane asked.
    XrInstanceCreateInfo more = *info; std::vector<const char*> ext(info->enabledExtensionNames, info->enabledExtensionNames + info->enabledExtensionCount);
    bool had = false; for (auto* n : ext) had |= !strcmp(n, XR_KHR_VISIBILITY_MASK_EXTENSION_NAME);
    loadCfg(); const bool add = !had && g_cfg.mask;      // left out completely while the mask is off
    if (add) { ext.push_back(XR_KHR_VISIBILITY_MASK_EXTENSION_NAME); more.enabledExtensionCount = (uint32_t)ext.size(); more.enabledExtensionNames = ext.data(); }
    XrResult r = li->nextInfo->nextCreateApiLayerInstance(&more, &next, inst); bool maskOk = XR_SUCCEEDED(r);
    if (!maskOk && add) { next = *li; next.nextInfo = li->nextInfo->next; r = li->nextInfo->nextCreateApiLayerInstance(info, &next, inst); }
    if (XR_FAILED(r)) { logf("xrCreateInstance failed below us: %d", r); return r; }
    n_gipa = li->nextInfo->nextGetInstanceProcAddr;
#define G(v, n) if (XR_FAILED(n_gipa(*inst, n, (PFN_xrVoidFunction*)&v)) || !v) { logf("missing %s", n); return XR_ERROR_INITIALIZATION_FAILED; }
    G(n_DestroyInstance, "xrDestroyInstance") G(n_CreateSession, "xrCreateSession") G(n_DestroySession, "xrDestroySession")
    G(n_CreateSwapchain, "xrCreateSwapchain") G(n_DestroySwapchain, "xrDestroySwapchain") G(n_EnumImages, "xrEnumerateSwapchainImages")
    G(n_Acquire, "xrAcquireSwapchainImage") G(n_Release, "xrReleaseSwapchainImage") G(n_WaitFrame, "xrWaitFrame")
    G(n_LocateViews, "xrLocateViews") G(n_EndFrame, "xrEndFrame")
#undef G
    n_PollEvent = nullptr; n_GetMask = nullptr; g_maskAsk = 1;
    if (XR_FAILED(n_gipa(*inst, "xrPollEvent", (PFN_xrVoidFunction*)&n_PollEvent))) n_PollEvent = nullptr;
    if (maskOk && g_cfg.mask && XR_FAILED(n_gipa(*inst, "xrGetVisibilityMaskKHR", (PFN_xrVoidFunction*)&n_GetMask))) n_GetMask = nullptr;
    if (g_cfg.mask) logf("MASK: visible-area extension %s", !n_GetMask ? "not available, the whole image is drawn" : had ? "available (X-Plane uses it too)" : "available (added by TAA)");
    if (!g_world.sh) g_world.sh = taaOpenShare();
    g_active = g_cfg.enabled != 0;
    char v[32]; size_t vn = 0; if (!getenv_s(&vn, v, "XPTAA_AUTOTEST") && vn) g_autoSec = atof(v);
    if (g_autoSec > 0) logf("AUTO: switching TAA every %.1f s", g_autoSec);
    g_keepDepth = false; for (auto* n = li->nextInfo->next; n; n = n->next) { logf("NEXT LAYER after TAA: %s", n->layerName); if (!strcmp(n->layerName, "XR_APILAYER_DIENERTECH_VECTORXR")) g_keepDepth = true; }
    if (g_keepDepth) logf("VectorXR gets the finished image and the depth");
    logf("INSTANCE created for '%s'", info->applicationInfo.applicationName);
    return r;
}
extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo* li, const char* name, XrNegotiateApiLayerRequest* rq) {
    if (!li || !rq || li->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO || rq->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST ||
        li->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION || li->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION) return XR_ERROR_INITIALIZATION_FAILED;
    if (name && strcmp(name, kLayerName)) return XR_ERROR_INITIALIZATION_FAILED;
    rq->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION; rq->layerApiVersion = XR_MAKE_VERSION(1, 0, 0);
    rq->getInstanceProcAddr = h_gipa; rq->createApiLayerInstance = layerCreateInstance;
    logf("LAYER loaded"); return XR_SUCCESS;
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        wchar_t p[MAX_PATH]; GetModuleFileNameW(h, p, MAX_PATH); g_dir = p; g_dir.resize(g_dir.find_last_of(L'\\'));
        MoveFileExW((g_dir + L"\\taa.log").c_str(), (g_dir + L"\\taa-previous.log").c_str(), MOVEFILE_REPLACE_EXISTING);
        g_log = _wfsopen((g_dir + L"\\taa.log").c_str(), L"w", _SH_DENYWR);
    }
    return TRUE;
}
