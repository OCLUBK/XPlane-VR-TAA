// VR TAA plugin for X-Plane 12.
//  1. At start, before X-Plane opens OpenXR, points the OpenXR loader (this process
//     only) at the TAA layer. If VectorXR or OFXR Bridge is switched on, it is loaded after TAA.
//  2. Every frame, passes the aircraft's movement to the layer.
//  3. Menu, commands and a floating panel (stays open in VR): on/off, sharpness, picture controls for day and night, for all aircraft or one, ready-made pictures, report; saved in taa\taa.ini.
#include "share.h"
#include <GL/gl.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <share.h>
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
static int (*GetB)(Ref, void*, int, int);
static void (*SysPath)(char*);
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
static int g_sharp = 385, g_sharpOut = 385; static bool g_on = true, g_link = true;      // thousandths: cockpit, outside; linked = both sliders move together
// Picture controls: a day set and a night set. The sliders change the set in use.
struct Pic { const char *key, *name; int lo; };
static const Pic kPic[5] = {{"brightness", "Brightness", -100}, {"contrast", "Contrast", -100}, {"shadows", "Shadows", 0}, {"highlights", "Highlights", 0}, {"vibrance", "Vibrance", -100}};
static int g_sets[2][2][5], (*g_pic)[5] = g_sets[0], g_set = 0, g_mode = 0;     // g_pic: the shared values, or this aircraft's own
static int g_outs[2][2][5]; static bool g_picLink[2] = {true, true};      // the same for everything outside; linked = equal to the cockpit
static int ownNow() { return g_pic == g_sets[1]; }
static int* picOf(int area) { return area ? g_outs[ownNow()][g_set] : g_pic[g_set]; }
static bool linked() { return g_link && g_picLink[ownNow()]; }      // the Link button: sharpness and picture together
static std::string g_plane; static bool g_planeSaved = false;      // "folder/file.acf"; it has a line in aircraft.ini
struct Look { const char* name; int v[5]; };
static const Look kLook[3] = {{"Natural", {0, 5, 20, 20, 8}}, {"Vivid", {0, 15, 15, 15, 35}}, {"Bright cockpit", {8, 0, 55, 15, 0}}};
static int g_before[2][5]; static bool g_canUndo[2] = {};      // what a ready-made picture replaced
static int g_fsr = -1, g_msaa = -1, g_fxaa = -1;                         // X-Plane's settings for VR, -1 = not known
static void (*PlaneFile)(int, char*, char*);
static const char* const kTip[3] = {"FSR is on and MSAA is off: edges may look jagged. Try FSR off, or MSAA X2.", "FXAA is on and blurs the picture. VR TAA works best with FXAA off.", "Turn FXAA off, it blurs the picture. FSR also needs MSAA X2, or edges may look jagged."};
// g_set: 0 day, 1 night; mode: 0 day, 1 night, 2 by the sun
static float g_from[10]; static DWORD g_fade = 0;    // changing sets takes three seconds
static Ref rSun; static std::string g_note; static DWORD g_noteAt = 0;
static void *g_menu; static int iOn, iPanel, iStatus; static std::string g_tStatus;
static LONG64 g_seen = 0; static DWORD g_seenAt = 0;
static bool g_oxr = false, g_logRead = false;      // X-Plane's log shows a running OpenXR session; the log could be read
enum { kToggle = 1, kSharper, kSofter, kPanel, kDayNight, kCmds = 5 };
static void* g_cmd[kCmds];

static void say(const std::string& s) { Debug(("[XPTAA] " + s + "\n").c_str()); }
static std::string utf8(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr); s.resize(n - 1); return s; }
static std::string readFile(const std::wstring& p) { std::string s; FILE* f = _wfsopen(p.c_str(), L"rb", _SH_DENYNO); if (!f) return s; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); return s; }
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
// Pictures for one aircraft, one line each in taa\aircraft.ini: "folder/file.acf = in use, five day values, five night values", then the same ten for outside if they are not linked. Not part of the download, so updates keep it.
static void savePlane() {
    if (g_plane.empty() || !g_planeSaved) return; std::wstring p = g_home + L"\\taa\\aircraft.ini"; std::string t = readFile(p), v = g_pic == g_sets[1] ? "1" : "0";
    WIN32_FILE_ATTRIBUTE_DATA d{}; if (t.empty() && GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) && (d.nFileSizeLow || d.nFileSizeHigh)) { say("could not read aircraft.ini, not saved"); return; }
    if (t.empty()) t = "; Pictures for single aircraft, written by the VR TAA panel. Delete a line to forget that aircraft.\r\n";
    for (auto& s : g_sets[1]) for (int x : s) v += " " + std::to_string(x); if (!g_picLink[1]) for (auto& s : g_outs[1]) for (int x : s) v += " " + std::to_string(x); setKey(t, g_plane.c_str(), v.c_str()); if (!writeFile(p, t)) say("could not save aircraft.ini");
}
static void save() {
    std::wstring p = g_home + L"\\taa\\taa.ini"; std::string t = readFile(p); char b[16];
    setKey(t, "enabled", g_on ? "1" : "0"); sprintf_s(b, "%.3f", g_sharp / 1000.); setKey(t, "sharpness", b); sprintf_s(b, "%.3f", g_sharpOut / 1000.); setKey(t, "sharpness_outside", b); setKey(t, "sharpness_linked", g_link ? "1" : "0");
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { sprintf_s(b, "%d", g_sets[0][k][i]); setKey(t, ((k ? "night_" : "") + std::string(kPic[i].key)).c_str(), b); }
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { sprintf_s(b, "%d", g_outs[0][k][i]); setKey(t, ((k ? "night_outside_" : "outside_") + std::string(kPic[i].key)).c_str(), b); } setKey(t, "picture_linked", g_picLink[0] ? "1" : "0");
    sprintf_s(b, "%d", g_mode); setKey(t, "picture", b);
    if (!writeFile(p, t)) say("could not save taa.ini"); savePlane();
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
static void readSettings();
// In VR for ten seconds, no frames reach TAA and X-Plane never started OpenXR: it is set to SteamVR, where no OpenXR layer can load.
static bool wrongRuntime(DWORD now, bool frames) {
    static bool in = false, wrong = false; static DWORD since = 0, read = 0; if (!rVr || !GetI(rVr) || frames) { in = wrong = false; return false; }
    if (!in) { in = true; since = read = now; } if (now - since < 10000 || now - read < 2000) return wrong;
    read = now; readSettings(); return wrong = g_logRead && !g_oxr;
}
static void refresh() {
    if (!g_menu) return; LONG a = g_share->active; if (a && !g_share->wantActive) g_on = a == 2;
    Check(g_menu, iOn, g_on ? 2 : 1);
    LONG64 f = g_share->frames; DWORD now = GetTickCount(); if (f != g_seen) { g_seen = f; g_seenAt = now ? now : 1; }
    const bool run = g_seenAt && now - g_seenAt < 3000, wrong = wrongRuntime(now, run);
    const char* s = g_admin ? "Status: cannot load, X-Plane is running as administrator" : wrong && (!a || g_on) ? "Not active: choose OpenXR in X-Plane's VR Hardware settings" : !a ? "Status: waiting for VR"
        : g_share->noDepth ? "Status: turn on Depth Reprojection in X-Plane's VR graphics settings" : !g_on ? "Status: off"
        : run ? (g_vector ? "Status: running, with VectorXR" : g_ofxr ? "Status: running, with OFXR" : "Status: running") : "Status: on, waiting for VR";
    if (g_tStatus != s) { g_tStatus = s; SetName(g_menu, iStatus, s, 0); }
}
static int kiloOf(int v) { return v < 0 ? 0 : v > 1000 ? 1000 : v; }
static void setSharp(int v) { g_sharp = kiloOf(v); InterlockedExchange(&g_share->wantSharp, g_sharp + 1); }
static void setSharpOut(int v) { g_sharpOut = kiloOf(v); InterlockedExchange(&g_share->wantSharpOut, g_sharpOut + 1); }
static void slideSharp(int area, int v) { const bool both = linked(); if (!both) g_link = false; if (both || !area) setSharp(v); if (both || area) setSharpOut(v); }
static void sendPic() {
    float a = 1; if (g_fade) { a = (GetTickCount() - g_fade) / 3000.f; if (a >= 1) { a = 1; g_fade = 0; } }
    const int* o = g_outs[ownNow()][g_set]; for (int i = 0; i < 5; ++i) { g_share->pic[i] = g_from[i] + (g_pic[g_set][i] / 100.f - g_from[i]) * a; g_share->picOut[i] = g_from[i + 5] + (o[i] / 100.f - g_from[i + 5]) * a; }
    g_share->picOn = 1;
}
static void noUndo() { g_canUndo[0] = g_canUndo[1] = false; }
static void setPic(int area, int i, int v) {
    v = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; const bool both = linked(); if (!both) g_picLink[ownNow()] = false;
    for (int a = 0; a < 2; ++a) if (both || a == area) picOf(a)[i] = v; g_fade = 0; sendPic();
}
static void setLink(bool on) {      // on: outside takes the sharpness and the day and night pictures of the cockpit. Off: nothing changes
    const int o = ownNow(); g_link = g_picLink[o] = on; noUndo(); if (!on) return;
    setSharpOut(g_sharp); memcpy(g_outs[o], g_sets[o], sizeof g_sets[o]); g_fade = 0; sendPic();
}
static void fade() { for (int i = 0; i < 5; ++i) { g_from[i] = g_share->pic[i]; g_from[i + 5] = g_share->picOut[i]; } g_fade = GetTickCount(); if (!g_fade) g_fade = 1; sendPic(); }
static void useSet(int k) { if (k == g_set) return; noUndo(); g_set = k; fade(); }
static int g_drag = 0;     // panel slider being dragged: 1 to 6 = cockpit, 7 to 12 = outside
static void bySun() { if (g_mode != 2 || !rSun || g_drag) return; float s = GetF(rSun); if (s < -3.5f) useSet(1); else if (s > -2.5f) useSet(0); }      // around the end of civil daylight; the gap stops it going back and forth
static void setMode(int m) { g_mode = m == 2 && !rSun ? 0 : m; if (g_mode < 2) useSet(g_mode); else bySun(); }
static void useOwn(bool own) {      // sliders and picture: this aircraft's own values, or the shared ones
    if (own == (g_pic == g_sets[1]) || (own && g_plane.empty())) return;
    if (own && !g_planeSaved) { memcpy(g_sets[1], g_sets[0], sizeof g_sets[0]); memcpy(g_outs[1], g_outs[0], sizeof g_outs[0]); g_picLink[1] = g_picLink[0]; g_planeSaved = true; }
    noUndo(); g_pic = g_sets[own]; fade(); save();
}
static void loadPlane() {           // the user aircraft may have changed
    if (!PlaneFile) return; if (g_drag) { g_drag = 0; save(); }
    char f[512]{}, p[1024]{}; PlaneFile(0, f, p); std::string s = p; for (char& c : s) if (c == '\\') c = '/'; size_t a = s.rfind('/'); if (a != std::string::npos && a) { a = s.rfind('/', a - 1); if (a != std::string::npos) s.erase(0, a + 1); } s.erase(0, s.find_first_not_of(" \t;"));
    if (s == g_plane) return; g_plane = s; g_planeSaved = false; noUndo(); int (*was)[5] = g_pic; bool own = false; g_pic = g_sets[0];
    std::string t = readFile(g_home + L"\\taa\\aircraft.ini"); size_t e = 0, q = s.empty() ? std::string::npos : findKey(t, s.c_str(), e);
    if (q != std::string::npos) {
        std::string l = t.substr(q, e - q); const char* c = strchr(l.c_str() + l.find(s) + s.size(), '='); long v[21]; int n = 0;
        while (c && n < 21) { char* z; v[n] = strtol(++c, &z, 10); if (z == c) break; c = z; ++n; if (*c != ' ') break; }
        if (n == 11 || n == 21) { g_picLink[1] = n == 11; for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { long x = v[1 + k * 5 + i]; g_sets[1][k][i] = x < kPic[i].lo ? kPic[i].lo : x > 100 ? 100 : (int)x; x = v[n == 21 ? 11 + k * 5 + i : 1 + k * 5 + i]; g_outs[1][k][i] = x < kPic[i].lo ? kPic[i].lo : x > 100 ? 100 : (int)x; } g_planeSaved = true; own = v[0] == 1; }
        else say("aircraft.ini: could not read the line for this aircraft");
    }
    if (own) g_pic = g_sets[1]; if (own || was != g_pic) fade();
}
static int look(int area) { for (int i = 0; i < 3; ++i) if (!memcmp(kLook[i].v, picOf(area), sizeof kLook[i].v)) return i; return -1; }
static void setLook(int area, int i) {        // pressing the one in use brings back what it replaced
    int now = look(area), v[5]; if (now == i && !g_canUndo[area]) return; memcpy(v, now == i ? g_before[area] : kLook[i].v, sizeof v);
    if (now == i) g_canUndo[area] = false; else if (now < 0 || !g_canUndo[area]) { memcpy(g_before[area], picOf(area), sizeof g_before[area]); g_canUndo[area] = true; }
    if (linked()) { g_canUndo[!area] = g_canUndo[area]; memcpy(g_before[!area], g_before[area], sizeof g_before[area]); }
    for (int k = 0; k < 5; ++k) setPic(area, k, v[k]); save();
}
static std::wstring logPath() { char s[1024]{}; if (SysPath) SysPath(s); wchar_t w[1024]{}; MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 1024); return std::wstring(w) + L"Log.txt"; }
// X-Plane's log has its FSR, MSAA and FXAA settings: at start the monitor's are read, then the VR ones. After that it logs each value it puts to use, also the VR ones just
// before the VR session starts. So what is in use when the session starts, and every change until it ends, is a VR setting.
static void readSettings() {
    static long long at = 0; static std::string rest; static bool& vr = g_oxr; static int seen[3] = {}, use[3] = {-1, -1, -1}; int* const val[3] = {&g_fsr, &g_msaa, &g_fxaa}; FILE* f = _wfsopen(logPath().c_str(), L"rb", _SH_DENYNO); if (!f) return;
    _fseeki64(f, 0, SEEK_END); if (_ftelli64(f) < at) { at = 0; rest.clear(); g_fsr = g_msaa = g_fxaa = -1; vr = false; for (int i = 0; i < 3; ++i) { seen[i] = 0; use[i] = -1; } } _fseeki64(f, at, SEEK_SET);
    char b[16384]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) {
        g_logRead = true; at += n; rest.append(b, n); size_t p = 0, e;
        while ((e = rest.find('\n', p)) != std::string::npos) {
            std::string l = rest.substr(p, e - p); p = e + 1;
            if (l.find("I/OXR: Session started") != std::string::npos) { vr = true; for (int i = 0; i < 3; ++i) if (use[i] >= 0) *val[i] = use[i]; } else if (l.find("I/OXR: Shutting down HMD") != std::string::npos) vr = false; size_t q = l.find("I/REN: Setting |"); if (q == std::string::npos) continue;
            int k = l.find("|FSR quality level ", q) != std::string::npos ? 0 : l.find("|HDR anti-aliasing ", q) != std::string::npos ? 1 : l.find("|Enable FXAA ", q) != std::string::npos ? 2 : -1; if (k < 0) continue;
            size_t s = l.find(" set to ", q), r = l.find(" read from prefs as ", q); if (s != std::string::npos) { use[k] = atoi(l.c_str() + s + 8); if (vr) *val[k] = use[k]; }
            else if (r != std::string::npos) { int x = atoi(l.c_str() + r + 20); if (++seen[k] == 1) use[k] = x; else if (seen[k] == 2) *val[k] = x; }
        }
        rest.erase(0, p); if (rest.size() > 65536) rest.clear();
    }
    fclose(f);
}
static const char* tipNow() { if (!g_on || !rVr || !GetI(rVr)) return nullptr; const bool jag = g_fsr > 0 && g_msaa == 0; return g_fxaa > 0 ? kTip[jag ? 2 : 1] : jag ? kTip[0] : nullptr; }
static void togglePanel();
static void act(int what) {
    if (what == kPanel) { togglePanel(); return; }
    if (what == kDayNight) { setMode(g_set ? 0 : 1); save(); return; }
    if (what == kToggle) { LONG a = g_share->active; if (a && !g_share->wantActive) g_on = a == 2; g_on = !g_on; InterlockedExchange(&g_share->wantActive, g_on ? 2 : 1); }
    else { auto step = [&](int v) { return what == kSharper ? (v / 50 + 1) * 50 : ((v + 49) / 50 - 1) * 50; }; setSharp(step(g_sharp)); setSharpOut(step(g_sharpOut)); }      // the buttons move both
    save(); refresh();
}
static void onMenu(void*, void* item) { act((int)(INT_PTR)item); }
static int onCmd(void*, int phase, void* what) { if (phase == 0) act((int)(INT_PTR)what); return 0; }

// ---------------------------------------------------------------- report for problem posts
static const char* const kVersion = "1.6";
static std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static void hide(std::string& t, const std::string& what, const char* with) {
    if (what.size() < 3) return; std::string w = lower(what), l = lower(t); size_t p = 0, n = strlen(with); while ((p = l.find(w, p)) != std::string::npos) { t.replace(p, w.size(), with); l.replace(p, w.size(), with); p += n; }
}
static void hideNames(std::string& t) {      // Windows user name, user folder and computer name
    std::string l = lower(t); for (size_t p = 0; (p = l.find("users", p)) != std::string::npos;) {
        p += 5; size_t a = p; while (a < t.size() && (t[a] == '\\' || t[a] == '/')) ++a; if (a == p) continue; size_t e = a; while (e < t.size() && !strchr("\\/\"\r\n;", t[e])) ++e;
        t.replace(a, e - a, "<user>"); l.replace(a, e - a, "<user>"); p = a + 6;
    }
    std::wstring h = env(L"USERPROFILE"); size_t c = h.find_last_of(L"\\/"); if (c != std::wstring::npos) hide(t, utf8(h.substr(c + 1)), "<user>");
    hide(t, utf8(env(L"USERNAME")), "<user>"); hide(t, utf8(env(L"COMPUTERNAME")), "<computer>");
}
static std::vector<std::string> lines(const std::string& t) { std::vector<std::string> o; for (size_t p = 0; p < t.size();) { size_t e = t.find('\n', p); if (e == std::string::npos) e = t.size(); std::string s = t.substr(p, e - p); while (!s.empty() && s.back() == '\r') s.pop_back(); o.push_back(s.substr(0, 400)); p = e + 1; } return o; }
static std::string text(const char* n) { Ref r = FindRef(n); char b[256]{}; if (r && GetB) GetB(r, b, 0, 250); return b; }
static void saveReport() {
    std::string o = std::string("VR TAA report\nVR TAA ") + kVersion + "\n" + g_tStatus + "\nAircraft: " + text("sim/aircraft/view/acf_ui_name") + " (" + text("sim/aircraft/view/acf_ICAO") + ")\nView: " + (GetI(rExt) ? "outside" : "cockpit") + "\n";
    readSettings(); auto num = [](int v) { return v < 0 ? std::string("unknown") : std::to_string(v); }; o += "X-Plane's VR settings: FSR " + num(g_fsr) + ", MSAA " + num(g_msaa) + ", FXAA " + num(g_fxaa) + " (0 = off)\nSharpness: cockpit " + std::to_string((g_sharp + 5) / 10) + "%, outside " + std::to_string((g_sharpOut + 5) / 10) + (g_link ? "%, linked" : "%") + "\nPicture:";
    for (int v : g_pic[g_set]) o += " " + std::to_string(v); if (!g_picLink[ownNow()]) { o += ", outside:"; for (int v : g_outs[ownNow()][g_set]) o += " " + std::to_string(v); } o += std::string(g_set ? " (night" : " (day") + (g_pic == g_sets[1] ? ", this aircraft only)\n" : ", all aircraft)\n"); int n = 0;
    o += "\n--- X-Plane Log.txt, only the lines about VR TAA, OpenXR layers and the FSR, MSAA and FXAA settings\n";
    for (auto& s : lines(readFile(logPath()))) if (++n == 1 || s.find("Vulkan Device ") != std::string::npos || s.find("XR_APILAYER") != std::string::npos || s.find("[XPTAA]") != std::string::npos || s.find("I/REN: Settings for profile") != std::string::npos || s.find("Setting |FSR quality level ") != std::string::npos || s.find("Setting |HDR anti-aliasing ") != std::string::npos || s.find("Setting |Enable FXAA ") != std::string::npos || s.find("I/OXR: Session started") != std::string::npos || s.find("I/OXR: Shutting down HMD") != std::string::npos) o += s + "\n";
    o += "\n--- taa.ini\n"; for (auto& s : lines(readFile(g_home + L"\\taa\\taa.ini"))) if (!s.empty() && s[0] != ';') o += s + "\n";
    std::vector<std::string> l = lines(readFile(g_home + L"\\taa\\taa.log")); o += "\n--- taa.log\n"; bool gap = false;
    { std::vector<std::string> k; size_t left = 0; for (auto& s : l) left += s.find("  SETTINGS:") != std::string::npos; for (auto& s : l) { if (s.find("  SETTINGS:") != std::string::npos && left-- > 3) continue; k.push_back(s); } l.swap(k); }      // one line per slider move: the last three will do
    static const char* const keep[] = {"  HEADSET", "  GRAPHICS CARD", "  SESSION", "  WARNING", "  MASK:", "  NEXT LAYER", " skipped ", " OUTSIDE:"}; int more = 0;
    for (size_t i = 0; i < l.size(); ++i) {
        bool k = i < 40 || i + 60 >= l.size(); if (!k && more < 100) for (auto* w : keep) if (l[i].find(w) != std::string::npos) { k = true; ++more; break; }
        if (k) o += l[i] + "\n"; else if (!gap) o += "...\n"; gap = !k;
    }
    hideNames(o); std::string t; for (char c : o) { if (c == '\n') t += '\r'; t += c; }
    bool ok = writeFile(g_home + L"\\VR-TAA-report.txt", t); g_note = ok ? "Saved in Resources\\plugins\\XPTAA: VR-TAA-report.txt" : "Could not save the report"; g_noteAt = GetTickCount(); say(ok ? "report saved" : "could not save the report");
}

// ---------------------------------------------------------------- floating panel
enum { kW = 740, kH = 620, kFont = 18, kHead = 16 };        // xplmFont_Proportional; half the width of a slider head
static void* g_win;
struct Box { int l, t, r, b; bool has(int x, int y) const { return x >= l && x <= r && y <= t && y >= b; } };
// Cockpit and outside side by side. Row 0 is sharpness, 1 to 5 the picture.
struct Layout { Box toggle, link, row[2][6], look[2][3], set[3], who[2], reset, report; };
static Layout layout(int L, int T) {
    Layout y; auto part = [](int l, int r, int i, int n, int t) { const int w = r - l + 6; return Box{l + w * i / n, t, l + w * (i + 1) / n - 6, t - 44}; };
    y.toggle = {L + kW - 140, T - 14, L + kW - 20, T - 62}; y.link = {L + 20, T - 74, L + 112, T - 118};
    for (int a = 0; a < 2; ++a) { const int x = L + 132 + a * 304; for (int i = 0; i < 6; ++i) y.row[a][i] = {x + 10, T - 126 - i * 46, x + 228, T - 172 - i * 46}; for (int i = 0; i < 3; ++i) y.look[a][i] = part(x, x + 284, i, 3, T - 412); }
    for (int i = 0; i < 3; ++i) y.set[i] = part(L + 20, L + 360, i, 3, T - 480); for (int i = 0; i < 2; ++i) y.who[i] = part(L + 380, L + kW - 20, i, 2, T - 480);
    y.reset = part(L + 20, L + kW - 20, 0, 2, T - 534); y.report = part(L + 20, L + kW - 20, 1, 2, T - 534); return y;
}
struct Rgb { float r, g, b; };
static const Rgb kBack{.106f, .122f, .137f}, kOff{.173f, .196f, .220f}, kTrack{.239f, .267f, .294f}, kLine{.35f, .38f, .416f}, kPale{.914f, .929f, .941f}, kDim{.706f, .741f, .773f}, kDark{.08f, .09f, .10f}, kArea[2] = {{.941f, .639f, .369f}, {.427f, .710f, .949f}};
// A box with round corners. The last pixel fades out, so the edges stay smooth. Clockwise and only GL_QUADS: X-Plane does not draw shapes that go the other way round.
static void shape(const Box& b, float rad, const Rgb& c) {
    float x[28], y[28], nx[28], ny[28]; for (int k = 0; k < 28; ++k) { const int q = k / 7; const float a = (q + (k % 7) / 6.f) * 1.5707963f; nx[k] = cosf(a); ny[k] = sinf(a); x[k] = (q == 0 || q == 3 ? b.r - rad : b.l + rad) + nx[k] * (rad - .5f); y[k] = (q < 2 ? b.t - rad : b.b + rad) + ny[k] * (rad - .5f); }
    glBegin(GL_QUADS); glColor4f(c.r, c.g, c.b, 1); for (int k = 27; k >= 3; k -= 2) { glVertex2f(x[0], y[0]); glVertex2f(x[k], y[k]); glVertex2f(x[k - 1], y[k - 1]); glVertex2f(x[k - 2], y[k - 2]); }
    glVertex2f(x[0], y[0]); glVertex2f(x[0], y[0]); glVertex2f(x[2], y[2]); glVertex2f(x[1], y[1]);
    for (int k = 28; k > 0; --k) { const int i = k % 28, j = k - 1; glColor4f(c.r, c.g, c.b, 1); glVertex2f(x[i], y[i]); glColor4f(c.r, c.g, c.b, 0); glVertex2f(x[i] + nx[i], y[i] + ny[i]); glVertex2f(x[j] + nx[j], y[j] + ny[j]); glColor4f(c.r, c.g, c.b, 1); glVertex2f(x[j], y[j]); } glEnd();
}
static void write(int x, int y, const char* s, const Rgb& c, int* wrap = nullptr) { float f[3] = {c.r, c.g, c.b}; Text(f, x, y, s, wrap, kFont); }
static int widthOf(const char* s) { return (int)TextWidth(kFont, s, (int)strlen(s)); }
static void button(const Box& b, const char* s, bool lit, const Rgb& on = kPale) { shape(b, 8, lit ? on : kOff); write((b.l + b.r - widthOf(s)) / 2, (b.t + b.b) / 2 - 5, s, lit ? kDark : kPale); }
static void outlined(const Box& b, const char* s, bool use) { shape(b, 8, kLine); shape({b.l + 1, b.t - 1, b.r - 1, b.b + 1}, 7, kBack); write((b.l + b.r - widthOf(s)) / 2, (b.t + b.b) / 2 - 5, s, use ? kPale : kLine); }
static int valueOf(int area, int row) { return row ? picOf(area)[row - 1] : ((area ? g_sharpOut : g_sharp) + 5) / 10; }
static void drawPanel(void* w, void*) {
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout y = layout(L, T); refresh();
    GfxState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(kBack.r, kBack.g, kBack.b, 1); glBegin(GL_QUADS); glVertex2i(L, B); glVertex2i(L, T); glVertex2i(R, T); glVertex2i(R, B); glEnd();
    std::string st = g_noteAt && GetTickCount() - g_noteAt < 15000 ? g_note : g_tStatus; if (!st.compare(0, 8, "Status: ")) { st.erase(0, 8); st[0] = (char)toupper(st[0]); }
    write(L + 20, T - 34, "VR TAA", kPale); write(L + 20, T - 57, st.c_str(), kDim);
    const Box pill{y.toggle.r - 76, y.toggle.t - 2, y.toggle.r, y.toggle.b + 2}; shape(pill, 22, g_on ? Rgb{.184f, .62f, .357f} : kLine); const int kx = g_on ? pill.r - 40 : pill.l + 4; shape({kx, pill.t - 4, kx + 36, pill.b + 4}, 18, {1, 1, 1});
    const char* word = g_on ? "On" : "Off"; write(pill.l - 10 - widthOf(word), (pill.t + pill.b) / 2 - 5, word, kPale);
    button(y.link, linked() ? "Linked" : "Link", linked()); write(L + 142, T - 101, "Cockpit", kArea[0]); write(L + 446, T - 101, "Outside", kArea[1]);
    char b[16]; bool any = false; write(L + 20, T - 439, "Presets", kPale);
    for (int i = 0; i < 6; ++i) {
        const int lo = i ? kPic[i - 1].lo : 0, m = (y.row[0][i].t + y.row[0][i].b) / 2; write(L + 20, m - 5, i ? kPic[i - 1].name : "Sharpness", kPale);
        for (int a = 0; a < 2; ++a) {
            const Box& t = y.row[a][i]; const int v = valueOf(a, i), z = t.l + (t.r - t.l) * (0 - lo) / (100 - lo), k = t.l + (t.r - t.l) * (v - lo) / (100 - lo); any |= i && v;
            shape({t.l, m + 4, t.r, m - 4}, 4, kTrack); if (abs(k - z) > kHead) shape({z < k ? z : k, m + 4, z < k ? k : z, m - 4}, 4, kArea[a]); shape({k - kHead, m + 17, k + kHead, m - 17}, 8, {1, 1, 1});
            sprintf_s(b, lo < 0 && v > 0 ? "+%d" : "%d", v); write(t.r + 56 - widthOf(b), m - 5, b, kPale);
        }
    }
    for (int a = 0; a < 2; ++a) { const int lk = look(a); for (int i = 0; i < 3; ++i) button(y.look[a][i], i == 2 ? "Bright" : kLook[i].name, lk == i, kArea[a]); }      // short for "Bright cockpit"
    const char* names[3] = {"Day", "Night", g_mode != 2 ? "Auto" : g_set ? "Auto: night" : "Auto: day"}; for (int i = 0; i < 3; ++i) button(y.set[i], names[i], g_mode == i);
    for (int i = 0; i < 2; ++i) button(y.who[i], i ? "This aircraft" : "All aircraft", ownNow() == i);
    outlined(y.reset, "Reset both pictures", any); outlined(y.report, "Save report", true);
    if (const char* tip = tipNow()) { int wrap = kW - 40; write(L + 20, T - 603, tip, {1, .78f, .30f}, &wrap); }
}
static void slideTo(int area, int row, int v) { if (row) setPic(area, row - 1, v); else slideSharp(area, v * 10); }
static int clickPanel(void* w, int x, int y, int phase, void*) {      // 1 press, 2 drag, 3 release
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout p = layout(L, T); static int grab = 0; auto slide = [&] {
        const int a = (g_drag - 1) / 6, i = (g_drag - 1) % 6, lo = i ? kPic[i - 1].lo : 0; const Box& t = p.row[a][i]; int v = lo + (int)lround((x + grab - t.l) * (100. - lo) / (t.r - t.l)); slideTo(a, i, i && abs(v) < 4 ? 0 : v);      // 0 is easy to find
    };
    if (phase == 1) {
        g_drag = 0;
        if (p.toggle.has(x, y)) act(kToggle); else if (p.link.has(x, y)) { setLink(!linked()); save(); }
        else if (p.reset.has(x, y)) { for (int a = 0; a < 2; ++a) for (int i = 0; i < 5; ++i) setPic(a, i, 0); save(); }
        else if (p.report.has(x, y)) saveReport(); else if (p.who[0].has(x, y)) useOwn(false); else if (p.who[1].has(x, y)) useOwn(true);
        else {
            for (int i = 0; i < 3; ++i) { if (p.set[i].has(x, y)) { setMode(i); save(); } for (int a = 0; a < 2; ++a) if (p.look[a][i].has(x, y)) setLook(a, i); }
            for (int a = 0; a < 2; ++a) for (int i = 0; i < 6; ++i) { Box s = p.row[a][i]; s.l -= kHead; s.r += kHead; if (!g_drag && s.has(x, y)) {
                const int lo = i ? kPic[i - 1].lo : 0, k = p.row[a][i].l + (p.row[a][i].r - p.row[a][i].l) * (valueOf(a, i) - lo) / (100 - lo); g_drag = 1 + a * 6 + i;
                grab = abs(x - k) <= kHead ? k - x : 0; if (!grab) slide();      // taken by its head it stays put until you move; elsewhere it jumps to the pointer
            } }
        }
    } else if (g_drag) { slide(); if (phase == 3) { g_drag = 0; save(); } }
    return 1;
}
static int noClick(void*, int, int, int, void*) { return 1; }
static void noKey(void*, char, int, char, void*, int) {}
static int noCursor(void*, int, int, void*) { return 0; }
static int wheelPanel(void* w, int x, int y, int, int clicks, void*) {     // changes the slider under it
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); Layout p = layout(L, T);
    for (int a = 0; a < 2; ++a) for (int i = 0; i < 6; ++i) { Box s = p.row[a][i]; s.l -= 14; s.r += 60; if (s.has(x, y)) { if (i) setPic(a, i - 1, picOf(a)[i - 1] + clicks); else slideSharp(a, (a ? g_sharpOut : g_sharp) + clicks * 10); save(); return 1; } }
    return 1;
}
static void closePanel() { if (g_win) DelWin(g_win); g_win = nullptr; g_drag = 0; }
static void openPanel() {       // always a new window, so in VR it appears in front of you
    closePanel(); readSettings(); int l, t, r, b; Screen(&l, &t, &r, &b); int L = (l + r - kW) / 2, T = (t + b + kH) / 2; if (T > t - 30) T = t - 30;      // small screens: keep the title bar in reach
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
    taaPublish(g_share, s); if (g_fade) sendPic();
    static DWORD last = 0, lastReg = 0, lastLog = 0; DWORD now = GetTickCount();
    if (now - last > 500) { last = now; refresh(); bySun(); }
    if (g_win && now - lastLog > 2000) { lastLog = now; readSettings(); }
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
    if (!ok) return 0; GetB = (decltype(GetB))GetProcAddress(m, "XPLMGetDatab"); SysPath = (decltype(SysPath))GetProcAddress(m, "XPLMGetSystemPath"); PlaneFile = (decltype(PlaneFile))GetProcAddress(m, "XPLMGetNthAircraftModel");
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
    g_on = getKey(ini, "enabled", 1) != 0; g_sharp = (int)lround(getKey(ini, "sharpness", .385) * 1000); g_sharp = kiloOf(g_sharp); g_sharpOut = kiloOf((int)lround(getKey(ini, "sharpness_outside", g_sharp / 1000.) * 1000));      // an older file: the same everywhere
    g_link = g_sharp == g_sharpOut && getKey(ini, "sharpness_linked", 1) != 0;      // two different values: never linked
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { int v = (int)lround(getKey(ini, ((k ? "night_" : "") + std::string(kPic[i].key)).c_str(), k ? g_pic[0][i] : 0)); g_pic[k][i] = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; }      // no night set yet: same as day
    bool same = true; for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { int v = (int)lround(getKey(ini, ((k ? "night_outside_" : "outside_") + std::string(kPic[i].key)).c_str(), g_sets[0][k][i])); g_outs[0][k][i] = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; same &= g_outs[0][k][i] == g_sets[0][k][i]; }
    g_picLink[0] = same && getKey(ini, "picture_linked", 1) != 0;
    rSun = FindRef("sim/graphics/scenery/sun_pitch_degrees"); setMode(getKey(ini, "picture", 0) == 2 ? 2 : getKey(ini, "picture", 0) == 1 ? 1 : 0); g_fade = 0; sendPic();
    g_admin = elevated(); if (g_admin) say("X-Plane is running as administrator: OpenXR ignores add-on layers then, so TAA cannot load");
    setupOpenXR(true);

    void* pm = PluginsMenu(); g_menu = NewMenu("VR TAA", pm, AddItem(pm, "VR TAA", nullptr, 0), onMenu, nullptr);
    auto it = [](void* menu, const char* n, int id) { return AddItem(menu, n, (void*)(INT_PTR)id, 0); };
    iOn = it(g_menu, "TAA on", kToggle); iPanel = it(g_menu, "Show / hide panel (sharpness, picture)", kPanel);
    AddLine(g_menu); iStatus = AddItem(g_menu, "Status", nullptr, 0); Enable(g_menu, iStatus, 0); refresh();
    const char* cn[kCmds][2] = {{"XPTAA/toggle", "VR TAA: on/off"}, {"XPTAA/sharper", "VR TAA: sharper"}, {"XPTAA/softer", "VR TAA: softer"}, {"XPTAA/panel", "VR TAA: show/hide panel"}, {"XPTAA/day_night", "VR TAA: switch between day and night picture"}};
    for (int i = 0; i < kCmds; ++i) { g_cmd[i] = NewCmd(cn[i][0], cn[i][1]); OnCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); }
    say("plugin ready");
    return 1;
}
API void XPluginStop() { closePanel(); for (int i = 0; i < kCmds; ++i) if (g_cmd[i]) OffCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); if (g_menu) DelMenu(g_menu); g_menu = nullptr; }
API int XPluginEnable() { loadPlane(); g_fade = 0; sendPic(); LoopDesc d{sizeof(LoopDesc), 1, tick, nullptr}; g_loop = CreateLoop(&d); if (g_loop) Schedule(g_loop, -1, 1); return g_loop != nullptr; }
API void XPluginDisable() { if (g_loop) DestroyLoop(g_loop); g_loop = nullptr; }
API void XPluginReceiveMessage(int, int msg, void* what) { if (msg == 102 && !what) loadPlane(); if ((msg == 109 || msg == 110) && g_win) { if (WinShown(g_win) && msg == 109) openPanel(); else closePanel(); } }   // entered / leaving VR
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
