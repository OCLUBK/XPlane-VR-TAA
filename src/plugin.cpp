// VR TAA plugin for X-Plane 12.
//  1. At start, before X-Plane opens OpenXR, points the OpenXR loader (this process
//     only) at the TAA layer. If VectorXR or OFXR Bridge is switched on, it is loaded after TAA.
//  2. Every frame, passes the aircraft's movement to the layer.
//  3. Menu, commands and a floating panel (stays open in VR): on/off, sharpness and picture controls, saved in taa\taa.ini.
#include "share.h"
#include <GL/gl.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>
#define API extern "C" __declspec(dllexport)
typedef void* Ref;
typedef float (*LoopFn)(float, float, int, void*);
typedef void (*MenuFn)(void*, void*);
typedef int (*CmdFn)(void*, int, void*);
struct LoopDesc { int structSize; int phase; LoopFn fn; void* refcon; };   // XPLMCreateFlightLoop_t
static Ref (*FindRef)(const char*);
static double (*GetD)(Ref);
static float (*GetF)(Ref);
static int (*GetI)(Ref);
static void* (*CreateLoop)(LoopDesc*);
static void (*DestroyLoop)(void*);
static void (*Schedule)(void*, float, int);
static void (*Debug)(const char*);
static void* (*PluginsMenu)();
static int (*AddItem)(void*, const char*, void*, int);
static void (*AddLine)(void*);
static void* (*NewMenu)(const char*, void*, int, MenuFn, void*);
static void (*DelMenu)(void*);
static void (*SetName)(void*, int, const char*, int);
static void (*Check)(void*, int, int);
static void (*Enable)(void*, int, int);
static void* (*NewCmd)(const char*, const char*);
static void (*OnCmd)(void*, CmdFn, int, void*);
static void (*OffCmd)(void*, CmdFn, int, void*);

struct WinDesc {            // XPLMCreateWindow_t
    int structSize, left, top, right, bottom, visible; void (*draw)(void*, void*); int (*click)(void*, int, int, int, void*); void (*key)(void*, char, int, char, void*, int);
    int (*cursor)(void*, int, int, void*); int (*wheel)(void*, int, int, int, int, void*); void* refcon; int decoration; int layer; int (*rightClick)(void*, int, int, int, void*);
};
static void* (*NewWin)(WinDesc*);
static void (*DelWin)(void*);
static void (*WinBox)(void*, int*, int*, int*, int*);
static int (*WinShown)(void*);
static void (*WinMode)(void*, int, int);
static void (*WinTitle)(void*, const char*);
static void (*WinLimits)(void*, int, int, int, int);
static void (*Screen)(int*, int*, int*, int*);
static void (*GfxState)(int, int, int, int, int, int, int);
static void (*Text)(float*, int, int, const char*, int*, int);
static float (*TextWidth)(int, const char*, int);
static Ref rVr;

static Ref rPos[3], rAng[3], rCam[3], rCamAng[3], rVel[3], rExt, rSx, rSz;
static void* g_loop; static TaaShare* g_share;
static std::wstring g_home;        // ...\plugins\XPTAA
static bool g_admin = false, g_ownSetup = false, g_ofxr = false, g_vector = false;
static int g_sharp = 385; static bool g_on = true;      // thousandths
struct Pic { const char *key, *name; int lo, v; };
static Pic g_pic[5] = {{"brightness", "Brightness", -100, 0}, {"contrast", "Contrast", -100, 0}, {"shadows", "Shadows", 0, 0}, {"highlights", "Highlights", 0, 0}, {"vibrance", "Vibrance", -100, 0}};
static void *g_menu; static int iOn, iPanel, iStatus; static std::string g_tStatus;
static LONG64 g_seen = 0; static DWORD g_seenAt = 0;
enum { kToggle = 1, kSharper, kSofter, kPanel, kCmds = 4 };
static void* g_cmd[kCmds];

static void say(const std::string& s) { Debug(("[XPTAA] " + s + "\n").c_str()); }
static std::string utf8(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr); s.resize(n - 1); return s; }
static std::string readFile(const std::wstring& p) { std::string s; FILE* f = nullptr; if (_wfopen_s(&f, p.c_str(), L"rb") || !f) return s; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); return s; }
static bool writeFile(const std::wstring& p, const std::string& s) {      // whole file or nothing
    std::wstring t = p + L".tmp"; FILE* f = nullptr; if (_wfopen_s(&f, t.c_str(), L"wb") || !f) return false;
    bool ok = fwrite(s.data(), 1, s.size(), f) == s.size(); ok &= fclose(f) == 0;
    return ok && MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
}
static std::wstring env(const wchar_t* n) { wchar_t b[8192]; DWORD k = GetEnvironmentVariableW(n, b, 8192); return k && k < 8192 ? std::wstring(b, k) : std::wstring(); }

// ---------------------------------------------------------------- settings file
static size_t findKey(const std::string& t, const char* key, size_t& end) {
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p); if (e == std::string::npos) e = t.size();
        size_t q = p; while (q < e && (t[q] == ' ' || t[q] == '\t')) ++q; size_t k = strlen(key);
        if (!t.compare(q, k, key) && (t[q + k] == ' ' || t[q + k] == '=')) { end = e > p && t[e - 1] == '\r' ? e - 1 : e; return p; }
        p = e + 1;
    }
    return std::string::npos;
}
static void setKey(std::string& t, const char* key, const char* val) {
    std::string line = std::string(key) + " = " + val; size_t e, p = findKey(t, key, e);
    if (p == std::string::npos) { if (!t.empty() && t.back() != '\n') t += "\r\n"; t += line + "\r\n"; } else t.replace(p, e - p, line);
}
static double getKey(const std::string& t, const char* key, double def) { size_t e, p = findKey(t, key, e); if (p == std::string::npos) return def; size_t q = t.find('=', p); return q == std::string::npos || q > e ? def : atof(t.c_str() + q + 1); }
static void save() {
    std::wstring p = g_home + L"\\taa\\taa.ini"; std::string t = readFile(p); char b[16];
    setKey(t, "enabled", g_on ? "1" : "0"); sprintf_s(b, "%.3f", g_sharp / 1000.); setKey(t, "sharpness", b);
    for (auto& p : g_pic) { sprintf_s(b, "%d", p.v); setKey(t, p.key, b); }
    if (!writeFile(p, t)) say("could not save taa.ini");
}

// ---------------------------------------------------------------- OpenXR setup
static std::string manifest(const char* name, const std::string& jsonPath) {
    return std::string("{ \"file_format_version\": \"1.0.0\", \"api_layer\": { \"name\": \"") + name + "\", \"library_path\": \"" + jsonPath + "\", \"api_version\": \"1.0\", \"implementation_version\": \"1\", \"description\": \"" + name + " (loaded by the VR TAA plugin)\" } }\n";
}
static std::string esc(const std::string& s) { std::string o; for (char c : s) { if (c == '\\' || c == '"') o += '\\'; o += c; } return o; }
static std::string unesc(const std::string& s) { std::string o; for (size_t i = 0; i < s.size(); ++i) { if (s[i] == '\\' && i + 1 < s.size()) ++i; o += s[i]; } return o; }
// Another layer's own registration, if it is switched on: its manifest, and its library path as a JSON string.
struct Found { std::string text, lib; size_t at = 0, len = 0; };      // at/len: where the path stands in the manifest
static Found findLayer(HKEY root, const wchar_t* want, const wchar_t* const* skip) {
    HKEY k; Found out; if (RegOpenKeyExW(root, L"SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit", 0, KEY_READ, &k)) return out;
    for (DWORD i = 0;; ++i) {
        wchar_t n[2048]; DWORD nl = 2048, ty = 0, v = 1, vl = sizeof v; LONG r = RegEnumValueW(k, i, n, &nl, nullptr, &ty, (BYTE*)&v, &vl);
        if (r == ERROR_NO_MORE_ITEMS) break; if (r || ty != REG_DWORD || v) continue;
        std::wstring p = n; size_t cut = p.find_last_of(L"\\/"); if (cut == std::wstring::npos) continue; std::wstring f = p.substr(cut + 1);
        bool ok = f.find(want) != std::wstring::npos; for (auto* s = skip; *s; ++s) ok &= f.find(*s) == std::wstring::npos; if (!ok) continue;
        std::string t = readFile(p); size_t a = t.find("\"library_path\""); if (a == std::string::npos) continue;
        a = t.find('"', t.find(':', a)); size_t b = a == std::string::npos ? a : a + 1; while (b < t.size() && t[b] != '"') b += t[b] == '\\' ? 2 : 1;
        if (a == std::string::npos || b >= t.size()) continue;
        std::string lib = t.substr(a + 1, b - a - 1), u = unesc(lib); wchar_t w[2048]; if (!MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, w, 2048)) continue;
        std::wstring full = w; if (full.size() < 2 || (full[1] != L':' && full[0] != L'\\')) { if (!full.compare(0, 2, L".\\") || !full.compare(0, 2, L"./")) full.erase(0, 2); full = p.substr(0, cut + 1) + full; lib = esc(utf8(full)); }
        if (GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES) { out.text = t; out.lib = lib; out.at = a + 1; out.len = b - a - 1; }
    }
    RegCloseKey(k); return out;
}
static std::string findOfxr() { static const wchar_t* const no[] = {L"x86", L"foveated", nullptr}; return findLayer(HKEY_CURRENT_USER, L"OFXRBridge", no).lib; }
// VectorXR: its own manifest (it lists extensions the loader must know) with the full library path. The switch-off variable is only for its own registration.
static std::string findVector() {
    static const wchar_t* const no[] = {L"spacewarp", nullptr}; Found f = findLayer(HKEY_LOCAL_MACHINE, L"XR_APILAYER_DIENERTECH_VECTORXR", no);
    if (f.lib.empty()) f = findLayer(HKEY_CURRENT_USER, L"XR_APILAYER_DIENERTECH_VECTORXR", no); if (f.lib.empty()) return "";
    f.text.replace(f.at, f.len, f.lib); size_t d = f.text.find("\"disable_environment\""); if (d != std::string::npos) f.text.insert(d + 1, "own_"); return f.text;
}
static bool elevated() { HANDLE t; TOKEN_ELEVATION e{}; DWORD n = 0; if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false; GetTokenInformation(t, TokenElevation, &e, sizeof e, &n); CloseHandle(t); return e.TokenIsElevated != 0; }
static std::wstring g_basePath, g_baseLayers; static bool g_vectorOff = false;
static const wchar_t* const kVectorOff = L"DISABLE_XR_APILAYER_DIENERTECH_VECTORXR";
static void setupOpenXR(bool first) {
    if (first) {
        g_basePath = env(L"XR_API_LAYER_PATH"); g_baseLayers = env(L"XR_ENABLE_API_LAYERS");
        if (g_baseLayers.find(L"XR_APILAYER_XPTAA") != std::wstring::npos) { say("started by the launcher, leaving its OpenXR setup alone"); return; }
        g_vectorOff = !env(kVectorOff).empty(); g_ownSetup = true;
    }
    std::wstring dir = g_home + L"\\layers"; CreateDirectoryW(dir.c_str(), nullptr);
    static std::string had; std::string ofxr = findOfxr(), vec = g_vectorOff ? "" : findVector(), now = ofxr + "\n" + vec; if (!first && had == now) return;
    had = now; g_ofxr = !ofxr.empty(); g_vector = !vec.empty();
    bool ok = writeFile(dir + L"\\XR_APILAYER_XPTAA.json", manifest("XR_APILAYER_XPTAA", esc(utf8(g_home + L"\\taa\\taa.dll"))));
    if (g_ofxr) ok &= writeFile(dir + L"\\XR_APILAYER_OFXRBridge.json", manifest("XR_APILAYER_OFXRBridge", ofxr)); else DeleteFileW((dir + L"\\XR_APILAYER_OFXRBridge.json").c_str());
    if (g_vector) ok &= writeFile(dir + L"\\XR_APILAYER_DIENERTECH_VECTORXR.json", vec); else DeleteFileW((dir + L"\\XR_APILAYER_DIENERTECH_VECTORXR.json").c_str());
    if (!ok) { say("could not write the layer files, TAA will not load"); return; }
    std::wstring names = L"XR_APILAYER_XPTAA"; if (g_vector) names += L";XR_APILAYER_DIENERTECH_VECTORXR"; if (g_ofxr) names += L";XR_APILAYER_OFXRBridge";
    SetEnvironmentVariableW(L"XR_API_LAYER_PATH", (g_basePath.empty() ? dir : dir + L";" + g_basePath).c_str());
    SetEnvironmentVariableW(L"XR_ENABLE_API_LAYERS", (g_baseLayers.empty() ? names : names + L";" + g_baseLayers).c_str());
    // Their own registrations would load them before TAA, so those copies stay out of this process.
    const wchar_t* off = g_ofxr ? L"1" : nullptr; SetEnvironmentVariableW(L"XRFG_DISABLE_OFXR_BRIDGE", off); SetEnvironmentVariableW(L"XRFG_DISABLE_OFXR_BRIDGE_X86", off);   // same layer name, would block the 64-bit one
    SetEnvironmentVariableW(L"OFXR_DISABLE_FOVEATED_LAYER", off); if (!g_vectorOff) SetEnvironmentVariableW(kVectorOff, g_vector ? L"1" : nullptr);
    say(std::string("OpenXR set up: TAA") + (g_vector ? ", then VectorXR" : "") + (g_ofxr ? ", then OFXR" : ""));
}
// ---------------------------------------------------------------- menu
static void refresh() {
    if (!g_menu) return; LONG a = g_share->active; if (a && !g_share->wantActive) g_on = a == 2;
    Check(g_menu, iOn, g_on ? 2 : 1);
    LONG64 f = g_share->frames; DWORD now = GetTickCount(); if (f != g_seen) { g_seen = f; g_seenAt = now ? now : 1; }
    const char* s = g_admin ? "Status: cannot load, X-Plane is running as administrator" : !a ? "Status: waiting for VR"
        : g_share->noDepth ? "Status: turn on Depth Reprojection in X-Plane's VR graphics settings" : !g_on ? "Status: off"
        : g_seenAt && now - g_seenAt < 3000 ? (g_vector ? "Status: running, with VectorXR" : g_ofxr ? "Status: running, with OFXR" : "Status: running") : "Status: on, waiting for VR";
    if (g_tStatus != s) { g_tStatus = s; SetName(g_menu, iStatus, s, 0); }
}
static void setSharp(int v) { g_sharp = v < 0 ? 0 : v > 1000 ? 1000 : v; InterlockedExchange(&g_share->wantSharp, g_sharp + 1); }
static void setPic(int i, int v) { Pic& p = g_pic[i]; p.v = v < p.lo ? p.lo : v > 100 ? 100 : v; InterlockedExchange(&g_share->wantPic[i], p.v + 101); }
static void togglePanel();
static void act(int what) {
    if (what == kPanel) { togglePanel(); return; }
    if (what == kToggle) { LONG a = g_share->active; if (a && !g_share->wantActive) g_on = a == 2; g_on = !g_on; InterlockedExchange(&g_share->wantActive, g_on ? 2 : 1); }
    else setSharp(what == kSharper ? (g_sharp / 50 + 1) * 50 : ((g_sharp + 49) / 50 - 1) * 50);
    save(); refresh();
}
static void onMenu(void*, void* item) { act((int)(INT_PTR)item); }
static int onCmd(void*, int phase, void* what) { if (phase == 0) act((int)(INT_PTR)what); return 0; }

// ---------------------------------------------------------------- floating panel
enum { kW = 400, kH = 468, kFont = 18 };        // xplmFont_Proportional
static void* g_win; static int g_drag = 0;     // 1 = sharpness, 2.. = picture
struct Box { int l, t, r, b; bool has(int x, int y) const { return x >= l && x <= r && y <= t && y >= b; } };
struct Layout { Box toggle, minus, plus, track, row[5], reset; };
static Layout layout(int L, int T) {
    Layout y = {{L + 16, T - 14, L + kW - 16, T - 62}, {L + 16, T - 104, L + 72, T - 152}, {L + kW - 72, T - 104, L + kW - 16, T - 152}, {L + 98, T - 104, L + kW - 98, T - 152}};
    for (int i = 0; i < 5; ++i) y.row[i] = {L + 156, T - 164 - i * 42, L + kW - 28, T - 204 - i * 42};
    y.reset = {L + 156, T - 380, L + kW - 28, T - 416}; return y;
}
static void quad(const Box& b, float r, float g, float bl, float a = 1) { glColor4f(r, g, bl, a); glBegin(GL_QUADS); glVertex2i(b.l, b.b); glVertex2i(b.l, b.t); glVertex2i(b.r, b.t); glVertex2i(b.r, b.b); glEnd(); }
static void label(const Box& b, const char* s) { float c[3] = {1, 1, 1}; int w = (int)TextWidth(kFont, s, (int)strlen(s)); Text(c, (b.l + b.r - w) / 2, (b.t + b.b) / 2 - 5, s, nullptr, kFont); }
static void drawPanel(void* w, void*) {
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout y = layout(L, T); refresh();
    GfxState(0, 0, 0, 0, 1, 0, 0);
    if (g_on) quad(y.toggle, .10f, .50f, .22f); else quad(y.toggle, .42f, .16f, .16f);
    quad(y.minus, .25f, .30f, .38f); quad(y.plus, .25f, .30f, .38f);
    int mid = (y.track.t + y.track.b) / 2, x = y.track.l + (y.track.r - y.track.l) * g_sharp / 1000;
    quad({y.track.l, mid + 5, y.track.r, mid - 5}, .15f, .17f, .20f); quad({y.track.l, mid + 5, x, mid - 5}, .25f, .60f, .90f); quad({x - 9, mid + 20, x + 9, mid - 20}, .92f, .95f, 1);
    label(y.toggle, g_on ? "TAA is ON  -  press to turn off" : "TAA is OFF  -  press to turn on"); label(y.minus, "-"); label(y.plus, "+");
    char b[48]; sprintf_s(b, "Sharpness  %d%%", (g_sharp + 5) / 10); label({L, T - 72, L + kW, T - 100}, b);
    bool any = false;
    for (int i = 0; i < 5; ++i) {
        const Pic& p = g_pic[i]; const Box& t = y.row[i]; any |= p.v != 0; int m = (t.t + t.b) / 2, w0 = t.r - t.l, z = t.l + w0 * (0 - p.lo) / (100 - p.lo), k = t.l + w0 * (p.v - p.lo) / (100 - p.lo);
        quad({t.l, m + 4, t.r, m - 4}, .15f, .17f, .20f); quad({z < k ? z : k, m + 4, z < k ? k : z, m - 4}, .25f, .60f, .90f); if (p.lo < 0) quad({z - 1, m + 9, z + 1, m - 9}, .45f, .50f, .55f);
        quad({k - 8, m + 15, k + 8, m - 15}, .92f, .95f, 1); float w1[3] = {1, 1, 1}; sprintf_s(b, p.lo < 0 && p.v > 0 ? "%s  +%d" : "%s  %d", p.name, p.v); Text(w1, L + 16, m - 5, b, nullptr, kFont);
    }
    if (any) quad(y.reset, .25f, .30f, .38f); else quad(y.reset, .13f, .15f, .18f); label(y.reset, "Reset picture");
    float c[3] = {.75f, .80f, .85f}; int wrap = kW - 32; Text(c, L + 16, T - 436, g_tStatus.c_str(), &wrap, kFont);
}
static int clickPanel(void* w, int x, int y, int phase, void*) {      // 1 press, 2 drag, 3 release
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout p = layout(L, T); auto slide = [&] {
        if (g_drag == 1) { setSharp((int)lround((x - p.track.l) * 100. / (p.track.r - p.track.l)) * 10); return; }
        int i = g_drag - 2, lo = g_pic[i].lo, v = lo + (int)lround((x - p.row[i].l) * (100. - lo) / (p.row[i].r - p.row[i].l)); setPic(i, abs(v) < 4 ? 0 : v);      // 0 is easy to find
    };
    if (phase == 1) {
        g_drag = 0; Box s = p.track; s.l -= 14; s.r += 14;      // the ends are easy to hit
        if (p.toggle.has(x, y)) act(kToggle); else if (p.minus.has(x, y)) act(kSofter); else if (p.plus.has(x, y)) act(kSharper); else if (s.has(x, y)) { g_drag = 1; slide(); }
        else if (p.reset.has(x, y)) { for (int i = 0; i < 5; ++i) setPic(i, 0); save(); }
        else for (int i = 0; i < 5; ++i) { s = p.row[i]; s.l -= 14; s.r += 14; if (s.has(x, y)) { g_drag = i + 2; slide(); break; } }
    } else if (g_drag) { slide(); if (phase == 3) { g_drag = 0; save(); } }
    return 1;
}
static int noClick(void*, int, int, int, void*) { return 1; }
static void noKey(void*, char, int, char, void*, int) {}
static int noCursor(void*, int, int, void*) { return 0; }
static int wheelPanel(void* w, int, int y, int, int clicks, void*) {     // over a picture slider: that one, otherwise sharpness
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout p = layout(L, T); int at = -1; for (int i = 0; i < 5; ++i) if (y <= p.row[i].t && y >= p.row[i].b) at = i;
    if (at >= 0) setPic(at, g_pic[at].v + clicks); else setSharp(g_sharp + clicks * 10); save(); return 1;
}
static void closePanel() { if (g_win) DelWin(g_win); g_win = nullptr; g_drag = 0; }
static void openPanel() {       // always a new window, so in VR it appears in front of you
    closePanel(); int l, t, r, b; Screen(&l, &t, &r, &b); int L = (l + r - kW) / 2, T = (t + b + kH) / 2;
    WinDesc d{sizeof(WinDesc), L, T, L + kW, T - kH, 1, drawPanel, clickPanel, noKey, noCursor, wheelPanel, nullptr, 1, 1, noClick};
    g_win = NewWin(&d); if (!g_win) { say("could not open the panel"); return; }
    WinTitle(g_win, "VR TAA"); WinLimits(g_win, kW, kH, kW, kH); WinMode(g_win, rVr && GetI(rVr) ? 5 : 0, -1);     // 5 = in VR
}
static void togglePanel() { if (g_win && WinShown(g_win)) closePanel(); else openPanel(); }

static Ref rAgl;
static float tick(float, float, int, void*) {
    TaaSample s{};
    for (int i = 0; i < 3; ++i) { s.pos[i] = GetD(rPos[i]); s.cam[i] = GetF(rCam[i]); s.vel[i] = GetF(rVel[i]); }
    s.psi = GetF(rAng[0]); s.theta = GetF(rAng[1]); s.phi = GetF(rAng[2]);
    s.camPsi = GetF(rCamAng[0]); s.camTheta = GetF(rCamAng[1]); s.camPhi = GetF(rCamAng[2]);
    float a = rSx ? GetF(rSx) : 0, b = rSz ? GetF(rSz) : 0; s.radius = a > b ? a : b; s.external = GetI(rExt); s.agl = rAgl ? GetF(rAgl) : -1;
    taaPublish(g_share, s);
    static DWORD last = 0, lastReg = 0; DWORD now = GetTickCount();
    if (now - last > 500) { last = now; refresh(); }
    if (g_ownSetup && !g_share->active && now - lastReg > 3000) { lastReg = now; setupOpenXR(false); }   // VectorXR or OFXR switched on or off before VR started
    return -1;      // next frame
}

API int XPluginStart(char* name, char* sig, char* desc) {
    strcpy_s(name, 256, "VR TAA"); strcpy_s(sig, 256, "local.xptaa.motion"); strcpy_s(desc, 256, "Temporal anti-aliasing in the headset, with on/off, sharpness and picture controls.");
    HMODULE m = GetModuleHandleA("XPLM_64.dll"); if (!m) return 0;
    bool ok = true; auto g = [&](auto& f, const char* n) { f = (std::remove_reference_t<decltype(f)>)GetProcAddress(m, n); ok &= f != nullptr; };
    g(FindRef, "XPLMFindDataRef"); g(GetD, "XPLMGetDatad"); g(GetF, "XPLMGetDataf"); g(GetI, "XPLMGetDatai");
    g(CreateLoop, "XPLMCreateFlightLoop"); g(DestroyLoop, "XPLMDestroyFlightLoop"); g(Schedule, "XPLMScheduleFlightLoop"); g(Debug, "XPLMDebugString");
    g(PluginsMenu, "XPLMFindPluginsMenu"); g(AddItem, "XPLMAppendMenuItem"); g(AddLine, "XPLMAppendMenuSeparator"); g(NewMenu, "XPLMCreateMenu"); g(DelMenu, "XPLMDestroyMenu");
    g(SetName, "XPLMSetMenuItemName"); g(Check, "XPLMCheckMenuItem"); g(Enable, "XPLMEnableMenuItem"); g(NewCmd, "XPLMCreateCommand"); g(OnCmd, "XPLMRegisterCommandHandler"); g(OffCmd, "XPLMUnregisterCommandHandler");
    g(NewWin, "XPLMCreateWindowEx"); g(DelWin, "XPLMDestroyWindow"); g(WinBox, "XPLMGetWindowGeometry"); g(WinShown, "XPLMGetWindowIsVisible"); g(WinMode, "XPLMSetWindowPositioningMode"); g(WinTitle, "XPLMSetWindowTitle");
    g(WinLimits, "XPLMSetWindowResizingLimits"); g(Screen, "XPLMGetScreenBoundsGlobal"); g(GfxState, "XPLMSetGraphicsState"); g(Text, "XPLMDrawString"); g(TextWidth, "XPLMMeasureString");
    if (!ok) return 0;
    auto r = [&](Ref& d, const char* n) { d = FindRef(n); if (!d) { say(std::string("missing dataref ") + n); ok = false; } };
#define P "sim/flightmodel/position/"
#define V "sim/graphics/view/view_"
    r(rPos[0], P "local_x"); r(rPos[1], P "local_y"); r(rPos[2], P "local_z"); r(rAng[0], P "psi"); r(rAng[1], P "theta"); r(rAng[2], P "phi");
    r(rVel[0], P "local_vx"); r(rVel[1], P "local_vy"); r(rVel[2], P "local_vz");
    r(rCam[0], V "x"); r(rCam[1], V "y"); r(rCam[2], V "z"); r(rCamAng[0], V "heading"); r(rCamAng[1], V "pitch"); r(rCamAng[2], V "roll"); r(rExt, V "is_external");
    rAgl = FindRef(P "y_agl"); rVr = FindRef("sim/graphics/VR/enabled"); rSx = FindRef("sim/aircraft/view/acf_size_x"); rSz = FindRef("sim/aircraft/view/acf_size_z");
    g_share = taaOpenShare(); if (!ok || !g_share) { say("could not start"); return 0; }

    HMODULE me = nullptr; wchar_t p[MAX_PATH * 2]; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&tick, &me);
    GetModuleFileNameW(me, p, MAX_PATH * 2); g_home = p; g_home.resize(g_home.find_last_of(L'\\')); g_home.resize(g_home.find_last_of(L'\\'));
    std::string ini = readFile(g_home + L"\\taa\\taa.ini");
    if (getKey(ini, "debug", 0) != 0) { setKey(ini, "debug", "0"); writeFile(g_home + L"\\taa\\taa.ini", ini); say("debug colours were left on: switched off"); }
    g_on = getKey(ini, "enabled", 1) != 0; g_sharp = (int)lround(getKey(ini, "sharpness", .385) * 1000); g_sharp = g_sharp < 0 ? 0 : g_sharp > 1000 ? 1000 : g_sharp;
    for (auto& p : g_pic) { p.v = (int)lround(getKey(ini, p.key, 0)); p.v = p.v < p.lo ? p.lo : p.v > 100 ? 100 : p.v; }
    g_admin = elevated(); if (g_admin) say("X-Plane is running as administrator: OpenXR ignores add-on layers then, so TAA cannot load");
    setupOpenXR(true);

    void* pm = PluginsMenu(); g_menu = NewMenu("VR TAA", pm, AddItem(pm, "VR TAA", nullptr, 0), onMenu, nullptr);
    auto it = [](void* menu, const char* n, int id) { return AddItem(menu, n, (void*)(INT_PTR)id, 0); };
    iOn = it(g_menu, "TAA on", kToggle); iPanel = it(g_menu, "Show / hide panel (sharpness, picture)", kPanel);
    AddLine(g_menu); iStatus = AddItem(g_menu, "Status", nullptr, 0); Enable(g_menu, iStatus, 0); refresh();
    const char* cn[kCmds][2] = {{"XPTAA/toggle", "VR TAA: on/off"}, {"XPTAA/sharper", "VR TAA: sharper"}, {"XPTAA/softer", "VR TAA: softer"}, {"XPTAA/panel", "VR TAA: show/hide panel"}};
    for (int i = 0; i < kCmds; ++i) { g_cmd[i] = NewCmd(cn[i][0], cn[i][1]); OnCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); }
    say("plugin ready");
    return 1;
}
API void XPluginStop() { closePanel(); for (int i = 0; i < kCmds; ++i) if (g_cmd[i]) OffCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); if (g_menu) DelMenu(g_menu); g_menu = nullptr; }
API int XPluginEnable() { LoopDesc d{sizeof(LoopDesc), 1, tick, nullptr}; g_loop = CreateLoop(&d); if (g_loop) Schedule(g_loop, -1, 1); return g_loop != nullptr; }
API void XPluginDisable() { if (g_loop) DestroyLoop(g_loop); g_loop = nullptr; }
API void XPluginReceiveMessage(int, int msg, void*) { if ((msg == 109 || msg == 110) && g_win) { if (WinShown(g_win) && msg == 109) openPanel(); else closePanel(); } }   // entered / leaving VR
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
