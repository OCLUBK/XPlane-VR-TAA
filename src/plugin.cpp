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
static void (*WinMove)(void*, int, int, int, int);
static void (*WinSizeVr)(void*, int, int);
static int (*InVr)(void*);
static void (*Screen)(int*, int*, int*, int*);
static void (*GfxState)(int, int, int, int, int, int, int);
static void (*Text)(float*, int, int, const char*, int*, int);
static float (*TextWidth)(int, const char*, int);
static Ref rVr;

static Ref rPos[3], rAng[3], rCam[3], rCamAng[3], rVel[3], rExt, rSx, rSz;
static void* g_loop; static TaaShare* g_share;
static std::wstring g_home;        // ...\plugins\XPTAA
static bool g_admin = false, g_ownSetup = false, g_ofxr = false, g_vector = false;
static bool g_adv = false;      // the panel: simple or advanced
static int g_sharp = 385, g_sharpOut = 385; static bool g_on = true, g_link = true;      // thousandths: cockpit, outside; linked = both sliders move together
// Picture controls: a day set and a night set. The sliders change the set in use.
struct Pic { const char *key, *name; int lo; };
static const Pic kPic[5] = {{"brightness", "Brightness", -100}, {"contrast", "Contrast", -100}, {"shadows", "Shadows", 0}, {"highlights", "Highlights", 0}, {"vibrance", "Vibrance", -100}};
static int g_sets[2][2][5], (*g_pic)[5] = g_sets[0], g_set = 0, g_mode = 0;     // g_pic: the shared values, or this aircraft's own
static int g_outs[2][2][5]; static bool g_picLink[2][5] = {{true, true, true, true, true}, {true, true, true, true, true}};      // the same for everything outside; each setting can be linked = equal to the cockpit
static int ownNow() { return g_pic == g_sets[1]; }
static int* picOf(int area) { return area ? g_outs[ownNow()][g_set] : g_pic[g_set]; }
static bool allLinked(int own) { for (bool b : g_picLink[own]) if (!b) return false; return true; }
static bool linked(int row) { return row ? g_picLink[ownNow()][row - 1] : g_link; }      // the Link button of one setting: 0 = sharpness, 1 to 5 = picture
static std::string g_plane; static bool g_planeSaved = false;      // "folder/file.acf"; it has a line in aircraft.ini
struct Look { const char* name; int v[5]; };
static const Look kLook[4] = {{"Original", {0, 0, 0, 0, 0}}, {"Natural", {0, 5, 20, 20, 8}}, {"Vivid", {0, 15, 15, 15, 35}}, {"Bright", {8, 0, 55, 15, 0}}};
static int g_before[2][5]; static bool g_canUndo[2] = {};      // what a ready-made picture replaced
static int g_fsr = -1, g_msaa = -1, g_fxaa = -1;                         // X-Plane's settings for VR, -1 = not known
static void (*PlaneFile)(int, char*, char*);
static const char* const kTip[3] = {"FSR is on and MSAA is off: edges may look jagged. Try FSR off, or MSAA X2.", "FXAA is on and blurs the picture. VR TAA works best with FXAA off.", "Turn FXAA off, it blurs the picture. FSR also needs MSAA X2, or edges may look jagged."};
// g_set: 0 day, 1 night; mode: 0 day, 1 night, 2 by the sun
static float g_from[10]; static DWORD g_fade = 0;    // changing sets takes three seconds
static Ref rSun; static std::string g_note; static DWORD g_noteAt = 0;
static void *g_menu; static int iOn, iPanel, iStatus; static std::string g_tStatus;
static const char* g_fail = nullptr;      // why TAA could not be set up at start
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
    ok = ok && MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING); if (!ok) DeleteFileW(t.c_str()); return ok;      // fails while any program has the file open
}
// An empty result of readFile can mean three things. Only a file that was really read, or really isn't there, may be written again: otherwise the settings in it would be lost.
enum Read { kRead, kMissing, kUnsure };      // unsure: locked, or empty because another program is just writing it
static Read readSure(const std::wstring& p, std::string& t) {
    t = readFile(p); WIN32_FILE_ATTRIBUTE_DATA d{}; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) { DWORD e = GetLastError(); return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? kMissing : kUnsure; }
    return !t.empty() && !d.nFileSizeHigh && d.nFileSizeLow == t.size() ? kRead : kUnsure;
}
static bool isEmpty(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA d{}; return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) && !d.nFileSizeLow && !d.nFileSizeHigh; }
static bool readPatient(const std::wstring& p, std::string& t) {      // only at start and when an aircraft loads: waits up to 0.2 s for another program
    for (int i = 0; i < 10; ++i) { if (i) Sleep(20); if (readSure(p, t) == kRead) return true; if (i == 0 && GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) return true; }
    return isEmpty(p);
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
// Pictures for one aircraft, one line each in taa\aircraft.ini: "folder/file.acf = in use, five day values, five night values", then, unless all are linked, the same ten for outside and which are linked (1 = brightness, 2 = contrast, 4, 8, 16, added up). Not part of the download, so updates keep it.
static bool writePlane(bool patient) {
    if (g_plane.empty() || !g_planeSaved) return true; std::wstring p = g_home + L"\\taa\\aircraft.ini"; std::string t, v = g_pic == g_sets[1] ? "1" : "0";
    if (readSure(p, t) == kUnsure && !(patient && isEmpty(p))) return false;
    if (t.empty()) t = "; Pictures for single aircraft, written by the VR TAA panel. Delete a line to forget that aircraft.\r\n";
    for (auto& s : g_sets[1]) for (int x : s) v += " " + std::to_string(x); if (!allLinked(1)) { int m = 0; for (auto& s : g_outs[1]) for (int x : s) v += " " + std::to_string(x); for (int i = 0; i < 5; ++i) m |= g_picLink[1][i] << i; v += " " + std::to_string(m); } setKey(t, g_plane.c_str(), v.c_str()); return writeFile(p, t);
}
static bool g_iniLate = false;      // taa.ini could not be read at start: nothing is saved until it has been
static bool writeIni(bool patient) {
    std::wstring p = g_home + L"\\taa\\taa.ini"; std::string t; char b[16]; if (g_iniLate || (readSure(p, t) == kUnsure && !(patient && isEmpty(p)))) return false;
    setKey(t, "enabled", g_on ? "1" : "0"); sprintf_s(b, "%.3f", g_sharp / 1000.); setKey(t, "sharpness", b); sprintf_s(b, "%.3f", g_sharpOut / 1000.); setKey(t, "sharpness_outside", b); setKey(t, "sharpness_linked", g_link ? "1" : "0");
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { sprintf_s(b, "%d", g_sets[0][k][i]); setKey(t, ((k ? "night_" : "") + std::string(kPic[i].key)).c_str(), b); }
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { sprintf_s(b, "%d", g_outs[0][k][i]); setKey(t, ((k ? "night_outside_" : "outside_") + std::string(kPic[i].key)).c_str(), b); } setKey(t, "picture_linked", allLinked(0) ? "1" : "0"); for (int i = 0; i < 5; ++i) setKey(t, (kPic[i].key + std::string("_linked")).c_str(), g_picLink[0][i] ? "1" : "0");
    sprintf_s(b, "%d", g_mode); setKey(t, "picture", b); setKey(t, "panel_advanced", g_adv ? "1" : "0");
    return writeFile(p, t);
}
// Another program may have a file open just now (the layer, a virus scanner, a backup). Then the save is repeated until it works, without holding up X-Plane.
static bool g_dueIni = false, g_duePlane = false; static int g_saveTries = 0; static DWORD g_saveAt = 0;
static void trySave() {
    const bool patient = g_saveTries >= 8; if (g_dueIni && writeIni(patient)) g_dueIni = false; if (g_duePlane && writePlane(patient)) g_duePlane = false;
    g_saveAt = GetTickCount(); if (!g_dueIni && !g_duePlane) { if (g_saveTries > 20) say("settings saved"); g_saveTries = 0; } else if (++g_saveTries == 20) say(g_dueIni ? "could not save taa.ini so far, still trying" : "could not save aircraft.ini so far, still trying");
}
static void save() { g_dueIni = g_duePlane = true; trySave(); }
static void saveAgain() { if ((g_dueIni || g_duePlane) && GetTickCount() - g_saveAt >= (g_saveTries < 20 ? 250u : 2000u)) trySave(); }
static void saveNow() {      // last chance: the aircraft changes or X-Plane closes
    for (int i = 0; i < 10 && (g_dueIni || g_duePlane); ++i) { if (i) Sleep(20); trySave(); } if (g_duePlane) { g_duePlane = false; say("could not save aircraft.ini"); } if (g_dueIni) say("could not save taa.ini");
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
        if (g_baseLayers.find(L"XR_APILAYER_XPTAA") != std::wstring::npos) { say("TAA is already in the OpenXR settings of this X-Plane (plugin loaded again?), leaving them alone"); return; }
        g_vectorOff = !env(kVectorOff).empty(); g_ownSetup = true;
    }
    std::wstring dir = g_home + L"\\layers"; CreateDirectoryW(dir.c_str(), nullptr);
    static std::string had; static bool done = false, told = false; std::string ofxr = findOfxr(), vec = g_vectorOff ? "" : findVector(), now = ofxr + "\n" + vec; if (!first && done && had == now) return;
    // A layer that is named below but cannot be loaded would keep VR from starting. So first everything has to be in place; if not, OpenXR is left as it is and this is tried again later.
    const std::wstring dll = g_home + L"\\taa\\taa.dll", fOfxr = dir + L"\\XR_APILAYER_OFXRBridge.json", fVec = dir + L"\\XR_APILAYER_DIENERTECH_VECTORXR.json";
    auto put = [&](const std::wstring& p, const std::string& s) { for (int i = 0;; ++i) { if (readFile(p) == s || writeFile(p, s)) return true; if (!first || i == 9) return false; Sleep(20); } };
    HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE); const char* bad = nullptr; if (m) FreeLibrary(m); else bad = "Status: cannot load, taa.dll is missing or damaged";      // looks at the file only, runs nothing
    if (!bad && !(put(dir + L"\\XR_APILAYER_XPTAA.json", manifest("XR_APILAYER_XPTAA", esc(utf8(dll)))) && (ofxr.empty() || put(fOfxr, manifest("XR_APILAYER_OFXRBridge", ofxr))) && (vec.empty() || put(fVec, vec)))) bad = "Status: could not write its files, please restart X-Plane";
    done = !bad; if (bad) { if (first) g_fail = bad; if (!told) say(std::string(bad + 8) + (first ? ". VR works without TAA" : ". The loading order stays as it was")); told = true; return; }
    had = now; g_ofxr = !ofxr.empty(); g_vector = !vec.empty(); told = false;
    std::wstring names = L"XR_APILAYER_XPTAA"; if (g_vector) names += L";XR_APILAYER_DIENERTECH_VECTORXR"; if (g_ofxr) names += L";XR_APILAYER_OFXRBridge";
    SetEnvironmentVariableW(L"XR_API_LAYER_PATH", (g_basePath.empty() ? dir : dir + L";" + g_basePath).c_str());
    SetEnvironmentVariableW(L"XR_ENABLE_API_LAYERS", (g_baseLayers.empty() ? names : names + L";" + g_baseLayers).c_str());
    // Their own registrations would load them before TAA, so those copies stay out of this process.
    const wchar_t* off = g_ofxr ? L"1" : nullptr; SetEnvironmentVariableW(L"XRFG_DISABLE_OFXR_BRIDGE", off); SetEnvironmentVariableW(L"XRFG_DISABLE_OFXR_BRIDGE_X86", off);   // same layer name, would block the 64-bit one
    SetEnvironmentVariableW(L"OFXR_DISABLE_FOVEATED_LAYER", off); if (!g_vectorOff) SetEnvironmentVariableW(kVectorOff, g_vector ? L"1" : nullptr);
    if (!g_ofxr) DeleteFileW(fOfxr.c_str()); if (!g_vector) DeleteFileW(fVec.c_str());      // only now that nothing names them any more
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
static void lateIni();
static void refresh() {
    lateIni(); saveAgain(); if (!g_menu) return; LONG a = g_share->active; if (a && !g_share->wantActive) g_on = a == 2;
    Check(g_menu, iOn, g_on ? 2 : 1);
    LONG64 f = g_share->frames; DWORD now = GetTickCount(); if (f != g_seen) { g_seen = f; g_seenAt = now ? now : 1; }
    const bool run = g_seenAt && now - g_seenAt < 3000, wrong = wrongRuntime(now, run);
    const char* s = g_admin ? "Status: cannot load, X-Plane is running as administrator" : g_fail && !a ? g_fail : wrong && (!a || g_on) ? "Not active: choose OpenXR in X-Plane's VR Hardware settings" : !a ? "Status: waiting for VR"
        : g_share->noDepth ? "Status: turn on Depth Reprojection in X-Plane's VR graphics settings" : !g_on ? "Status: off"
        : run ? (g_vector ? "Status: running, with VectorXR" : g_ofxr ? "Status: running, with OFXR" : "Status: running") : "Status: on, waiting for VR";
    if (g_tStatus != s) { g_tStatus = s; SetName(g_menu, iStatus, s, 0); }
}
static int kiloOf(int v) { return v < 0 ? 0 : v > 1000 ? 1000 : v; }
static void setSharp(int v) { g_sharp = kiloOf(v); InterlockedExchange(&g_share->wantSharp, g_sharp + 1); }
static void setSharpOut(int v) { g_sharpOut = kiloOf(v); InterlockedExchange(&g_share->wantSharpOut, g_sharpOut + 1); }
static void slideSharp(int area, int v) { const bool both = g_link; if (both || !area) setSharp(v); if (both || area) setSharpOut(v); }
static void sendPic() {
    float a = 1; if (g_fade) { a = (GetTickCount() - g_fade) / 3000.f; if (a >= 1) { a = 1; g_fade = 0; } }
    const int* o = g_outs[ownNow()][g_set]; for (int i = 0; i < 5; ++i) { g_share->pic[i] = g_from[i] + (g_pic[g_set][i] / 100.f - g_from[i]) * a; g_share->picOut[i] = g_from[i + 5] + (o[i] / 100.f - g_from[i + 5]) * a; }
    g_share->picOn = 1;
}
static void noUndo() { g_canUndo[0] = g_canUndo[1] = false; }
static void setPic(int area, int i, int v) {
    v = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; const bool both = linked(i + 1);
    for (int a = 0; a < 2; ++a) if (both || a == area) picOf(a)[i] = v; g_fade = 0; sendPic();
}
static void setLink(int row, bool on) {      // on: outside takes the cockpit's value of this setting, for day and night. Off: nothing changes
    if (!row) { g_link = on; if (on) setSharpOut(g_sharp); return; }
    const int o = ownNow(), i = row - 1; g_picLink[o][i] = on; noUndo(); if (!on) return; for (int k = 0; k < 2; ++k) g_outs[o][k][i] = g_sets[o][k][i]; g_fade = 0; sendPic();
}
static void fade() { for (int i = 0; i < 5; ++i) { g_from[i] = g_share->pic[i]; g_from[i + 5] = g_share->picOut[i]; } g_fade = GetTickCount(); if (!g_fade) g_fade = 1; sendPic(); }
static void useSet(int k) { if (k == g_set) return; noUndo(); g_set = k; fade(); }
static int g_drag = 0;     // panel slider being dragged: 1 to 6 = cockpit, 7 to 12 = outside
static void bySun() { if (g_mode != 2 || !rSun || g_drag) return; float s = GetF(rSun); if (s < -3.5f) useSet(1); else if (s > -2.5f) useSet(0); }      // around the end of civil daylight; the gap stops it going back and forth
static void setMode(int m) { g_mode = m == 2 && !rSun ? 0 : m; if (g_mode < 2) useSet(g_mode); else bySun(); }
static void useOwn(bool own) {      // sliders and picture: this aircraft's own values, or the shared ones
    if (own == (g_pic == g_sets[1]) || (own && g_plane.empty())) return;
    if (own && !g_planeSaved) { memcpy(g_sets[1], g_sets[0], sizeof g_sets[0]); memcpy(g_outs[1], g_outs[0], sizeof g_outs[0]); memcpy(g_picLink[1], g_picLink[0], sizeof g_picLink[0]); g_planeSaved = true; }
    noUndo(); g_pic = g_sets[own]; fade(); save();
}
static void loadPlane() {           // the user aircraft may have changed
    if (!PlaneFile) return; if (g_drag) { g_drag = 0; save(); } if (g_duePlane) saveNow();
    char f[512]{}, p[1024]{}; PlaneFile(0, f, p); std::string s = p; for (char& c : s) if (c == '\\') c = '/'; size_t a = s.rfind('/'); if (a != std::string::npos && a) { a = s.rfind('/', a - 1); if (a != std::string::npos) s.erase(0, a + 1); } s.erase(0, s.find_first_not_of(" \t;"));
    if (s == g_plane) return; g_plane = s; g_planeSaved = false; noUndo(); int (*was)[5] = g_pic; bool own = false; g_pic = g_sets[0];
    std::string t; if (!readPatient(g_home + L"\\taa\\aircraft.ini", t)) { say("could not read aircraft.ini: this aircraft gets the shared picture"); g_plane.clear(); }      // not known: so its line cannot be overwritten either
    size_t e = 0, q = s.empty() ? std::string::npos : findKey(t, s.c_str(), e);
    if (q != std::string::npos) {
        std::string l = t.substr(q, e - q); const char* c = strchr(l.c_str() + l.find(s) + s.size(), '='); long v[22]; int n = 0;
        while (c && n < 22) { char* z; v[n] = strtol(++c, &z, 10); if (z == c) break; c = z; ++n; if (*c != ' ') break; }
        if (n == 11 || n >= 21) { for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { long x = v[1 + k * 5 + i]; g_sets[1][k][i] = x < kPic[i].lo ? kPic[i].lo : x > 100 ? 100 : (int)x; x = v[n >= 21 ? 11 + k * 5 + i : 1 + k * 5 + i]; g_outs[1][k][i] = x < kPic[i].lo ? kPic[i].lo : x > 100 ? 100 : (int)x; } for (int i = 0; i < 5; ++i) g_picLink[1][i] = (n == 11 || (n == 22 && v[21] >> i & 1)) && g_outs[1][0][i] == g_sets[1][0][i] && g_outs[1][1][i] == g_sets[1][1][i]; g_planeSaved = true; own = v[0] == 1; }
        else say("aircraft.ini: could not read the line for this aircraft");
    }
    if (own) g_pic = g_sets[1]; if (own || was != g_pic) fade();
}
static int look(int area) { for (int i = 0; i < 4; ++i) if (!memcmp(kLook[i].v, picOf(area), sizeof kLook[i].v)) return i; return -1; }
static void setLook(int area, int i) {        // pressing the one in use brings back what it replaced
    int now = look(area), v[5]; if (now == i && !g_canUndo[area]) return; memcpy(v, now == i ? g_before[area] : kLook[i].v, sizeof v);
    if (now == i) g_canUndo[area] = false; else if (now < 0 || !g_canUndo[area]) { memcpy(g_before[area], picOf(area), sizeof g_before[area]); g_canUndo[area] = true; }
    if (allLinked(ownNow())) { g_canUndo[!area] = g_canUndo[area]; memcpy(g_before[!area], g_before[area], sizeof g_before[area]); } else for (bool b : g_picLink[ownNow()]) if (b) g_canUndo[!area] = false;      // linked settings change on the other side as well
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
static const char* const kVersion = "1.7";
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
    for (int v : g_pic[g_set]) o += " " + std::to_string(v); if (!allLinked(ownNow())) { o += ", outside:"; for (int v : g_outs[ownNow()][g_set]) o += " " + std::to_string(v); } o += std::string(g_set ? " (night" : " (day") + (g_pic == g_sets[1] ? ", this aircraft only)\n" : ", all aircraft)\n"); int n = 0;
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
enum { kFont = 18, kSmall = 0, kHead = 14, kPad = 20, kBand = 72 };        // xplmFont_Proportional and xplmFont_Basic; half the width of a slider head; margin; height of the header
static void* g_win; static int g_tile = 1;      // simple or advanced; the tile in use: 0 = look, 1 to 6 = sharpness and picture, 7 = setup
static int panelW() { return g_adv ? 660 : 520; } static int panelH() { return g_adv ? 460 : 350; }
struct Box { int l, t, r, b; bool has(int x, int y) const { return x >= l && x <= r && y <= t && y >= b; } };
// Everything you can press. Areas: 0 = cockpit, 1 = outside, 2 = both (the slider and the looks of the simple panel).
enum { hToggle = 1, hSimple, hAdvanced, hLink, hReset, hReport, hSet = 10, hWho = 20, hTile = 30, hLook = 40, hStep = 60, hSlide = 70 };      // hLook + area * 4 + look, hStep + area * 2 + up
struct Hot { Box b; int id; };
static Box trackOf(int area, int L, int T) { const int t = T - (area == 2 ? 250 : 298 + area * 60), a = area == 2 ? 96 : 172, b = area == 2 ? 424 : 514; return {L + a, t, L + b, t - 54}; }
static std::vector<Hot> hots(int L, int T) {
    std::vector<Hot> h; const int R = L + panelW() - kPad; auto part = [](int l, int r, int i, int n, int t, int tall) { const int w = r - l + 8; return Box{l + w * i / n, t, l + w * (i + 1) / n - 8, t - tall}; };
    h.push_back({{R - 84, T - 12, R, T - 60}, hToggle}); h.push_back({{R - 276, T - 16, R - 190, T - 56}, hSimple}); h.push_back({{R - 186, T - 16, R - 100, T - 56}, hAdvanced});
    auto slider = [&](int a) { const Box t = trackOf(a, L, T); h.push_back({{t.l - 76, t.t - 1, t.l - 24, t.b + 1}, hStep + a * 2}); h.push_back({{t.r + 24, t.t - 1, t.r + 76, t.b + 1}, hStep + a * 2 + 1}); h.push_back({{t.l - 20, t.t, t.r + 20, t.b}, hSlide + a}); };
    if (!g_adv) { for (int i = 0; i < 4; ++i) h.push_back({part(L + kPad, R, i, 4, T - 106, 104), hLook + 8 + i}); slider(2); return h; }
    for (int i = 0; i < 8; ++i) h.push_back({part(L + kPad, R, i % 4, 4, T - 88 - i / 4 * 74, 66), hTile + i});
    if (g_tile == 7) { for (int i = 0; i < 3; ++i) h.push_back({part(L + kPad, R, i, 3, T - 244, 50), hSet + i}); for (int i = 0; i < 2; ++i) { h.push_back({part(L + kPad, R, i, 2, T - 302, 50), hWho + i}); h.push_back({part(L + kPad, R, i, 2, T - 360, 50), hReset + i}); } return h; }
    h.push_back({{R - 110, T - 244, R, T - 290}, hLink});
    for (int a = 0; a < 2; ++a) if (g_tile) slider(a); else for (int i = 0; i < 4; ++i) h.push_back({part(L + 104, R - 6, i, 4, T - 302 - a * 60, 46), hLook + a * 4 + i});
    return h;
}
struct Rgb { float r, g, b; };
static constexpr Rgb hex(int c) { return {(c >> 16 & 255) / 255.f, (c >> 8 & 255) / 255.f, (c & 255) / 255.f}; }
// Clearly lighter than black: dark greys all look black in a headset.
static constexpr Rgb kBack = hex(0x45413d), kTop = hex(0x664b28), kOff = hex(0x5b5650), kTrack = hex(0x2b2825), kPale = hex(0xfaf7f2), kDim = hex(0xdcd3c7), kDark = hex(0x1d1812), kSel = hex(0xf7bf6a), kGreen = hex(0x2f9e5b), kWhite = hex(0xffffff);
static constexpr Rgb kArea[2] = {kSel, hex(0xa6d1fa)}, kRow[2] = {hex(0x614a2c), hex(0x34506c)}, kKey[2] = {hex(0x7f6540), hex(0x4c6d90)}, kGroove[2] = {hex(0x33261a), hex(0x1b2c3e)};      // cockpit amber, outside blue
// A box with round corners. The last pixel fades out, so the edges stay smooth. Clockwise and only GL_QUADS: X-Plane does not draw shapes that go the other way round.
static void shape(const Box& b, float rad, const Rgb& c) {
    float x[28], y[28], nx[28], ny[28]; for (int k = 0; k < 28; ++k) { const int q = k / 7; const float a = (q + (k % 7) / 6.f) * 1.5707963f; nx[k] = cosf(a); ny[k] = sinf(a); x[k] = (q == 0 || q == 3 ? b.r - rad : b.l + rad) + nx[k] * (rad - .5f); y[k] = (q < 2 ? b.t - rad : b.b + rad) + ny[k] * (rad - .5f); }
    glBegin(GL_QUADS); glColor4f(c.r, c.g, c.b, 1); for (int k = 27; k >= 3; k -= 2) { glVertex2f(x[0], y[0]); glVertex2f(x[k], y[k]); glVertex2f(x[k - 1], y[k - 1]); glVertex2f(x[k - 2], y[k - 2]); }
    glVertex2f(x[0], y[0]); glVertex2f(x[0], y[0]); glVertex2f(x[2], y[2]); glVertex2f(x[1], y[1]);
    for (int k = 28; k > 0; --k) { const int i = k % 28, j = k - 1; glColor4f(c.r, c.g, c.b, 1); glVertex2f(x[i], y[i]); glColor4f(c.r, c.g, c.b, 0); glVertex2f(x[i] + nx[i], y[i] + ny[i]); glVertex2f(x[j] + nx[j], y[j] + ny[j]); glColor4f(c.r, c.g, c.b, 1); glVertex2f(x[j], y[j]); } glEnd();
}
static void plain(float l, float t, float r, float b, const Rgb& c) { glColor4f(c.r, c.g, c.b, 1); glBegin(GL_QUADS); glVertex2f(l, b); glVertex2f(l, t); glVertex2f(r, t); glVertex2f(r, b); glEnd(); }
static void write(int x, int y, const char* s, const Rgb& c, int* wrap = nullptr, int font = kFont) { float f[3] = {c.r, c.g, c.b}; Text(f, x, y, s, wrap, font); }
static int widthOf(const char* s) { return (int)TextWidth(kFont, s, (int)strlen(s)); }
static void centred(const Box& b, int y, const char* s, const Rgb& c) { write((b.l + b.r - widthOf(s)) / 2, y, s, c); }
static void rightOf(int r, int y, const char* s, const Rgb& c) { write(r - widthOf(s), y, s, c); }
static int g_hx, g_hy; static DWORD g_hAt = 0;      // where the pointer is
static void key(const Box& b, const Rgb& c) { if (g_hAt && GetTickCount() - g_hAt < 300 && b.has(g_hx, g_hy)) shape({b.l - 3, b.t + 3, b.r + 3, b.b - 3}, 13, kWhite); shape(b, 10, c); }      // with a bright edge while you point at it
static void button(const Box& b, const char* s, bool lit, const Rgb& on = kSel, const Rgb& off = kOff) { key(b, lit ? on : off); centred(b, (b.t + b.b) / 2 - 5, s, lit ? kDark : kPale); }
static int valueOf(int area, int row) { return row ? picOf(area == 1)[row - 1] : ((area == 1 ? g_sharpOut : g_sharp) + 5) / 10; }
static int lowOf(int row) { return row ? kPic[row - 1].lo : 0; }
static std::string textOf(int area, int row) { const int v = valueOf(area, row); return (lowOf(row) < 0 && v > 0 ? "+" : "") + std::to_string(v); }
static void drawScene(const Box& b, int i) {       // what a look does, as a little picture: sky, hills, top of the instrument panel
    static constexpr Rgb c[4][3] = {{hex(0x7d9db5), hex(0x5d6b58), hex(0x25282b)}, {hex(0x7ba6c4), hex(0x647a56), hex(0x3c4145)}, {hex(0x3f9be6), hex(0x5f9a34), hex(0x2b2f33)}, {hex(0xa9c8dd), hex(0x87997c), hex(0x6d747a)}}; static const float hill[7] = {.52f, .64f, .50f, .58f, .70f, .55f, .62f};
    shape(b, 8, c[i][0]); glColor4f(c[i][1].r, c[i][1].g, c[i][1].b, 1); glBegin(GL_QUADS); const float w = (b.r - b.l) / 6.f, h = (float)(b.t - b.b);
    for (int k = 0; k < 6; ++k) { const float x = b.l + k * w; glVertex2f(x, b.b + 10.f); glVertex2f(x, b.b + h * hill[k]); glVertex2f(x + w, b.b + h * hill[k + 1]); glVertex2f(x + w, b.b + 10.f); } glEnd();
    shape({b.l, b.b + 20, b.r, b.b}, 8, c[i][2]);
}
static void drawSlider(int area, int row, int L, int T) {
    const Box t = trackOf(area, L, T); const int lo = lowOf(row), v = valueOf(area, row), m = (t.t + t.b) / 2, z = t.l + (t.r - t.l) * (0 - lo) / (100 - lo), k = t.l + (t.r - t.l) * (v - lo) / (100 - lo); const bool near_ = g_hAt && GetTickCount() - g_hAt < 300 && Box{t.l - 20, t.t, t.r + 20, t.b}.has(g_hx, g_hy);
    shape({t.l, m + 5, t.r, m - 5}, 5, area == 2 ? kTrack : kGroove[area]); if (abs(k - z) > kHead) shape({z < k ? z : k, m + 5, z < k ? k : z, m - 5}, 5, area == 2 ? kSel : kArea[area]); if (lo < 0) plain(z - 1.5f, m + 11.f, z + 1.5f, m - 11.f, kDim);      // the mark at 0
    if (near_ || g_drag) shape({k - kHead - 3, m + 23, k + kHead + 3, m - 23}, 13, area == 2 ? kSel : kArea[area]); shape({k - kHead, m + 20, k + kHead, m - 20}, 11, kWhite);
}
static void drawPanel(void* w, void*) {
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); refresh(); const int W = panelW(), E = L + W - kPad; char b[16];
    GfxState(0, 0, 0, 0, 1, 0, 0); plain((float)L, (float)T, (float)R, (float)B, kBack); plain((float)L, (float)T, (float)R, T - (float)kBand, kTop);
    std::string st = g_noteAt && GetTickCount() - g_noteAt < 15000 ? g_note : g_tStatus; if (!st.compare(0, 8, "Status: ")) { st.erase(0, 8); st[0] = (char)toupper(st[0]); }
    write(L + kPad, T - 32, "VR TAA", kPale); sprintf_s(b, "v%s", kVersion); write(L + kPad + widthOf("VR TAA") + 8, T - 32, b, kDim, nullptr, kSmall);
    const bool fits = widthOf(st.c_str()) <= W - 2 * kPad - 292; write(L + kPad, T - 54, fits ? st.c_str() : "See below", kDim);      // long messages have a place of their own at the bottom
    const char* tip = fits ? tipNow() : st.c_str(); if (tip) { int wrap = W - 2 * kPad; write(L + kPad, T - panelH() + 26, tip, hex(0xffd98a), &wrap); }
    shape({E - 280, T - 12, E - 96, T - 60}, 13, hex(0x4a3518));
    if (!g_adv) { write(L + kPad, T - 94, "Look", kDim); write(L + kPad, T - 236, "Sharpness", kPale); rightOf(E, T - 236, textOf(0, 0).c_str(), kPale); }
    else if (g_tile < 7) {
        write(L + kPad, T - 272, g_tile ? g_tile > 1 ? kPic[g_tile - 2].name : "Sharpness" : "Look", kPale);
        for (int a = 0; a < 2; ++a) { const Box t = trackOf(a, L, T); shape({L + 10, t.t + 1, L + W - 10, t.b - 1}, 12, kRow[a]); write(L + kPad, (t.t + t.b) / 2 - 5, a ? "Outside" : "Cockpit", kArea[a]); if (g_tile) rightOf(E, (t.t + t.b) / 2 - 5, textOf(a, g_tile - 1).c_str(), kPale); }
    }
    const char* sets[3] = {"Day", "Night", g_mode != 2 ? "Auto" : g_set ? "Auto: night" : "Auto: day"}; const int lk[2] = {look(0), look(1)};
    for (const Hot& h : hots(L, T)) {
        const Box& q = h.b; const int i = h.id, m = (q.t + q.b) / 2;
        if (i == hToggle) { key(q, g_on ? kGreen : kOff); shape(g_on ? Box{q.r - 44, q.t - 4, q.r - 4, q.b + 4} : Box{q.l + 4, q.t - 4, q.l + 44, q.b + 4}, 9, kWhite); write(g_on ? q.l + 12 : q.r - 32, m - 5, g_on ? "On" : "Off", kWhite); }
        else if (i == hSimple || i == hAdvanced) button(q, i == hSimple ? "Simple" : "Advanced", g_adv == (i == hAdvanced), kSel, hex(0x4a3518));
        else if (i == hLink) { const bool on = g_tile ? linked(g_tile - 1) : allLinked(ownNow()); button(q, g_tile ? on ? "Linked" : "Link" : on ? "All linked" : "Link all", on); } else if (i == hReset) button(q, "Reset both pictures", false); else if (i == hReport) button(q, "Save report", false);
        else if (i >= hSlide) drawSlider(i - hSlide, g_adv ? g_tile - 1 : 0, L, T);
        else if (i >= hStep) { const int a = (i - hStep) / 2; key(q, a == 2 ? kOff : kKey[a]); const float x = (q.l + q.r) / 2.f, y = (float)m; plain(x - 8, y + 1.5f, x + 8, y - 1.5f, kPale); if (i & 1) plain(x - 1.5f, y + 8, x + 1.5f, y - 8, kPale); }
        else if (i >= hLook + 8) { const int n = i - hLook - 8; const bool lit = lk[0] == n && lk[1] == n; key(q, lit ? kSel : kOff); drawScene({q.l + 6, q.t - 6, q.r - 6, q.t - 70}, n); centred(q, q.b + 13, kLook[n].name, lit ? kDark : kPale); }
        else if (i >= hLook) { const int a = (i - hLook) / 4, n = (i - hLook) % 4; button(q, kLook[n].name, lk[a] == n, kArea[a], kKey[a]); }
        else if (i >= hTile) {
            const int n = i - hTile; const bool lit = n == g_tile; key(q, lit ? kSel : kOff); write(q.l + 12, q.t - 27, n == 7 ? "Setup" : n > 1 ? kPic[n - 2].name : n ? "Sharpness" : "Look", lit ? kDark : kPale);
            if (n == 7) write(q.l + 12, q.b + 13, "Day, aircraft", lit ? kDark : kDim);
            else if (n ? linked(n - 1) : allLinked(ownNow())) { write(q.l + 12, q.b + 13, n ? textOf(0, n - 1).c_str() : lk[0] < 0 ? "Custom" : kLook[lk[0]].name, lit ? kDark : kPale); write(q.r - 12 - widthOf("linked"), q.b + 13, "linked", lit ? kDark : kDim); }
            else for (int a = 0; a < 2; ++a) { const std::string s = n ? textOf(a, n - 1) : lk[a] < 0 ? "Custom" : kLook[lk[a]].name; write(a ? q.r - 12 - widthOf(s.c_str()) : q.l + 12, q.b + 13, s.c_str(), lit ? kDark : kArea[a]); }
        }
        else if (i >= hWho) button(q, i > hWho ? "This aircraft" : "All aircraft", ownNow() == i - hWho); else button(q, sets[i - hSet], g_mode == i - hSet);
    }
}
static void slideTo(int area, int row, int v) { if (row) setPic(area, row - 1, v); else { if (area == 2) g_link = true; slideSharp(area, v * 10); } }      // area 2, the simple panel: one value for both sides, so they are linked from then on
static void setLooks(int i) {      // simple panel: a look for both sides. Pressed again, both go back
    const int o = ownNow(); const bool lit = look(0) == i && look(1) == i; if (lit && !g_canUndo[0] && !g_canUndo[1]) return;
    for (int a = 0; a < 2; ++a) {
        if (lit) { if (g_canUndo[a]) memcpy(picOf(a), g_before[a], sizeof g_before[a]); g_canUndo[a] = false; continue; }
        if (look(a) < 0 || !g_canUndo[a]) { memcpy(g_before[a], picOf(a), sizeof g_before[a]); g_canUndo[a] = true; } memcpy(picOf(a), kLook[i].v, sizeof kLook[i].v);
    }
    for (int k = 0; k < 5; ++k) if (g_picLink[o][k]) picOf(1)[k] = picOf(0)[k]; g_fade = 0; sendPic(); save();
}
static bool g_fit = false;      // the size was just changed
static void setAdv(bool on) {      // the top right corner stays where it is, so the pointer is still on the button
    if (on == g_adv) return; g_adv = on; save(); int L, T, R, B; WinBox(g_win, &L, &T, &R, &B); const int w = panelW(), h = panelH(); WinLimits(g_win, w, h, w, h); if (InVr(g_win)) WinSizeVr(g_win, w, h); else WinMove(g_win, R - w, T, R, T - h); g_fit = true;
}
static int clickPanel(void* w, int x, int y, int phase, void*) {      // 1 press, 2 drag, 3 release
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); static int grab = 0; g_hx = x; g_hy = y; g_hAt = GetTickCount(); auto slide = [&] {
        const int a = (g_drag - 1) / 6, i = (g_drag - 1) % 6, lo = lowOf(i); const Box t = trackOf(a, L, T); int v = lo + (int)lround((x + grab - t.l) * (100. - lo) / (t.r - t.l)); slideTo(a, i, i && abs(v) < 4 ? 0 : v);      // 0 is easy to find
    };
    if (phase == 1) {
        if (g_drag) { g_drag = 0; save(); }      // the release never came
        for (const Hot& h : hots(L, T)) if (h.b.has(x, y)) {
            const int i = h.id, row = g_adv ? g_tile - 1 : 0;
            if (i == hToggle) act(kToggle); else if (i == hSimple || i == hAdvanced) setAdv(i == hAdvanced); else if (i == hLink) { if (g_tile) setLink(g_tile - 1, !linked(g_tile - 1)); else { const bool on = !allLinked(ownNow()); for (int k = 1; k < 6; ++k) setLink(k, on); } save(); }      // on the look page: the five picture settings together
            else if (i == hReset) { noUndo(); for (int a = 0; a < 2; ++a) for (int k = 0; k < 5; ++k) setPic(a, k, 0); save(); } else if (i == hReport) saveReport();
            else if (i >= hSlide) {
                const int a = i - hSlide, lo = lowOf(row); const Box t = trackOf(a, L, T); const int k = t.l + (t.r - t.l) * (valueOf(a, row) - lo) / (100 - lo); g_drag = 1 + a * 6 + row;
                grab = abs(x - k) <= kHead ? k - x : 0; if (!grab) slide();      // taken by its head it stays put until you move; elsewhere it jumps to the pointer
            }
            else if (i >= hStep) { const int a = (i - hStep) / 2, v = valueOf(a, row) + 100; slideTo(a, row, (i & 1 ? v / 5 + 1 : (v + 4) / 5 - 1) * 5 - 100); save(); }      // to the next multiple of 5
            else if (i >= hLook + 8) setLooks(i - hLook - 8); else if (i >= hLook) setLook((i - hLook) / 4, (i - hLook) % 4); else if (i >= hTile) g_tile = i - hTile;
            else if (i >= hWho) useOwn(i > hWho); else { setMode(i - hSet); save(); }
            break;
        }
    } else if (g_drag) { slide(); if (phase == 3) { g_drag = 0; save(); } }
    return 1;
}
static int noClick(void*, int, int, int, void*) { return 1; }
static void noKey(void*, char, int, char, void*, int) {}
static int overPanel(void*, int x, int y, void*) { g_hx = x; g_hy = y; g_hAt = GetTickCount(); return 0; }
static int wheelPanel(void* w, int x, int y, int, int clicks, void*) {     // changes the slider under it
    int L, T, R, B; WinBox(w, &L, &T, &R, &B); const int row = g_adv ? g_tile - 1 : 0;
    for (const Hot& h : hots(L, T)) if (h.id >= hSlide && h.b.has(x, y)) { const int a = h.id - hSlide; if (row) setPic(a, row - 1, picOf(a)[row - 1] + clicks); else { if (a < 2) slideSharp(a, (a ? g_sharpOut : g_sharp) + clicks * 10); else slideTo(2, 0, valueOf(0, 0) + clicks); } save(); return 1; }
    return 1;
}
static void closePanel() { if (g_win) DelWin(g_win); g_win = nullptr; g_fit = false; g_hAt = 0; if (g_drag) { g_drag = 0; save(); } }      // also while a slider is held
static void openPanel() {       // always a new window, so in VR it appears in front of you
    closePanel(); readSettings(); const int w = panelW(), h = panelH(); int l, t, r, b; Screen(&l, &t, &r, &b); int L = (l + r - w) / 2, T = (t + b + h) / 2; if (T > t - 30) T = t - 30;      // small screens: keep the title bar in reach
    WinDesc d{sizeof(WinDesc), L, T, L + w, T - h, 1, drawPanel, clickPanel, noKey, overPanel, wheelPanel, nullptr, 1, 1, noClick};
    g_win = NewWin(&d); if (!g_win) { say("could not open the panel"); return; }
    WinTitle(g_win, "VR TAA"); WinLimits(g_win, w, h, w, h); WinMode(g_win, rVr && GetI(rVr) ? 5 : 0, -1);     // 5 = in VR
}
static void checkSize() { if (!g_fit || !g_win || g_drag) return; g_fit = false; int L, T, R, B; WinBox(g_win, &L, &T, &R, &B); if (R - L != panelW() || T - B != panelH()) { say("the panel did not change size, opening it again"); openPanel(); } }
static void togglePanel() { if (g_win && WinShown(g_win)) closePanel(); else openPanel(); }

static void loadIni(std::string& ini) {
    if (getKey(ini, "debug", 0) != 0) { setKey(ini, "debug", "0"); say(writeFile(g_home + L"\\taa\\taa.ini", ini) ? "debug colours were left on: switched off" : "debug colours were left on, could not switch them off"); }
    g_on = getKey(ini, "enabled", 1) != 0; g_sharp = (int)lround(getKey(ini, "sharpness", .385) * 1000); g_sharp = kiloOf(g_sharp); g_sharpOut = kiloOf((int)lround(getKey(ini, "sharpness_outside", g_sharp / 1000.) * 1000));      // an older file: the same everywhere
    g_link = g_sharp == g_sharpOut && getKey(ini, "sharpness_linked", 1) != 0;      // two different values: never linked
    for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { int v = (int)lround(getKey(ini, ((k ? "night_" : "") + std::string(kPic[i].key)).c_str(), k ? g_sets[0][0][i] : 0)); g_sets[0][k][i] = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; }      // no night set yet: same as day
    bool same[5] = {true, true, true, true, true}, all = getKey(ini, "picture_linked", 1) != 0; for (int k = 0; k < 2; ++k) for (int i = 0; i < 5; ++i) { int v = (int)lround(getKey(ini, ((k ? "night_outside_" : "outside_") + std::string(kPic[i].key)).c_str(), g_sets[0][k][i])); g_outs[0][k][i] = v < kPic[i].lo ? kPic[i].lo : v > 100 ? 100 : v; same[i] &= g_outs[0][k][i] == g_sets[0][k][i]; }
    for (int i = 0; i < 5; ++i) g_picLink[0][i] = same[i] && getKey(ini, (kPic[i].key + std::string("_linked")).c_str(), all) != 0;      // a file from 1.6 has one answer for all five
    g_adv = getKey(ini, "panel_advanced", g_link && allLinked(0) ? 0 : 1) != 0;      // first time: simple, unless the two sides already have their own settings
    setMode(getKey(ini, "picture", 0) == 2 ? 2 : getKey(ini, "picture", 0) == 1 ? 1 : 0); g_fade = 0; sendPic();
}
static void lateIni() {      // it was locked at start: read as soon as that is possible
    static DWORD at = 0; if (!g_iniLate || GetTickCount() - at < 250) return; at = GetTickCount(); std::string t; if (readSure(g_home + L"\\taa\\taa.ini", t) == kUnsure) return; g_iniLate = false; loadIni(t); say("taa.ini read");
}
static Ref rAgl;
static float tick(float, float, int, void*) {
    TaaSample s{};
    for (int i = 0; i < 3; ++i) { s.pos[i] = GetD(rPos[i]); s.cam[i] = GetF(rCam[i]); s.vel[i] = GetF(rVel[i]); }
    s.psi = GetF(rAng[0]); s.theta = GetF(rAng[1]); s.phi = GetF(rAng[2]);
    s.camPsi = GetF(rCamAng[0]); s.camTheta = GetF(rCamAng[1]); s.camPhi = GetF(rCamAng[2]);
    float a = rSx ? GetF(rSx) : 0, b = rSz ? GetF(rSz) : 0; s.radius = a > b ? a : b; s.external = GetI(rExt); s.agl = rAgl ? GetF(rAgl) : -1;
    taaPublish(g_share, s); if (g_fade) sendPic();
    static DWORD last = 0, lastReg = 0, lastLog = 0; DWORD now = GetTickCount();
    if (now - last > 500) { last = now; if (g_drag && g_win && !WinShown(g_win)) { g_drag = 0; save(); } refresh(); bySun(); checkSize(); }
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
    g(WinLimits, "XPLMSetWindowResizingLimits"); g(WinMove, "XPLMSetWindowGeometry"); g(WinSizeVr, "XPLMSetWindowGeometryVR"); g(InVr, "XPLMWindowIsInVR"); g(Screen, "XPLMGetScreenBoundsGlobal"); g(GfxState, "XPLMSetGraphicsState"); g(Text, "XPLMDrawString"); g(TextWidth, "XPLMMeasureString");
    if (!ok) return 0; GetB = (decltype(GetB))GetProcAddress(m, "XPLMGetDatab"); SysPath = (decltype(SysPath))GetProcAddress(m, "XPLMGetSystemPath"); PlaneFile = (decltype(PlaneFile))GetProcAddress(m, "XPLMGetNthAircraftModel");
    auto r = [&](Ref& d, const char* n) { d = FindRef(n); if (!d) { say(std::string("missing dataref ") + n); ok = false; } };
#define P "sim/flightmodel/position/"
#define V "sim/graphics/view/view_"
    r(rPos[0], P "local_x"); r(rPos[1], P "local_y"); r(rPos[2], P "local_z"); r(rAng[0], P "psi"); r(rAng[1], P "theta"); r(rAng[2], P "phi");
    r(rVel[0], P "local_vx"); r(rVel[1], P "local_vy"); r(rVel[2], P "local_vz");
    r(rCam[0], V "x"); r(rCam[1], V "y"); r(rCam[2], V "z"); r(rCamAng[0], V "heading"); r(rCamAng[1], V "pitch"); r(rCamAng[2], V "roll"); r(rExt, V "is_external");
    rAgl = FindRef(P "y_agl"); rVr = FindRef("sim/graphics/VR/enabled"); rSx = FindRef("sim/aircraft/view/acf_size_x"); rSz = FindRef("sim/aircraft/view/acf_size_z");
    rSun = FindRef("sim/graphics/scenery/sun_pitch_degrees"); g_share = taaOpenShare(); if (!ok || !g_share) { say("could not start"); return 0; }

    HMODULE me = nullptr; wchar_t p[MAX_PATH * 2]; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&tick, &me);
    GetModuleFileNameW(me, p, MAX_PATH * 2); g_home = p; g_home.resize(g_home.find_last_of(L'\\')); g_home.resize(g_home.find_last_of(L'\\'));
    { std::string ini; g_iniLate = !readPatient(g_home + L"\\taa\\taa.ini", ini); if (g_iniLate) { ini.clear(); say("could not read taa.ini yet, trying again"); } loadIni(ini); }
    g_admin = elevated(); if (g_admin) say("X-Plane is running as administrator: OpenXR ignores add-on layers then, so TAA cannot load. VR works without it");
    else setupOpenXR(true);      // OpenXR would still look for the layer, not find it, and VR would not start

    void* pm = PluginsMenu(); g_menu = NewMenu("VR TAA", pm, AddItem(pm, "VR TAA", nullptr, 0), onMenu, nullptr);
    auto it = [](void* menu, const char* n, int id) { return AddItem(menu, n, (void*)(INT_PTR)id, 0); };
    iOn = it(g_menu, "TAA on", kToggle); iPanel = it(g_menu, "Show / hide panel (sharpness, picture)", kPanel);
    AddLine(g_menu); iStatus = AddItem(g_menu, "Status", nullptr, 0); Enable(g_menu, iStatus, 0); refresh();
    const char* cn[kCmds][2] = {{"XPTAA/toggle", "VR TAA: on/off"}, {"XPTAA/sharper", "VR TAA: sharper"}, {"XPTAA/softer", "VR TAA: softer"}, {"XPTAA/panel", "VR TAA: show/hide panel"}, {"XPTAA/day_night", "VR TAA: switch between day and night picture"}};
    for (int i = 0; i < kCmds; ++i) { g_cmd[i] = NewCmd(cn[i][0], cn[i][1]); OnCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); }
    say("plugin ready");
    return 1;
}
API void XPluginStop() { closePanel(); saveNow(); for (int i = 0; i < kCmds; ++i) if (g_cmd[i]) OffCmd(g_cmd[i], onCmd, 1, (void*)(INT_PTR)(i + 1)); if (g_menu) DelMenu(g_menu); g_menu = nullptr; }
API int XPluginEnable() { loadPlane(); g_fade = 0; sendPic(); LoopDesc d{sizeof(LoopDesc), 1, tick, nullptr}; g_loop = CreateLoop(&d); if (g_loop) Schedule(g_loop, -1, 1); return g_loop != nullptr; }
API void XPluginDisable() { saveNow(); if (g_loop) DestroyLoop(g_loop); g_loop = nullptr; }
API void XPluginReceiveMessage(int, int msg, void* what) { if (msg == 102 && !what) loadPlane(); if ((msg == 109 || msg == 110) && g_win) { if (WinShown(g_win) && msg == 109) openPanel(); else closePanel(); } }   // entered / leaving VR
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
