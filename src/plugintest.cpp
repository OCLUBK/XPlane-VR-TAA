// usage: plugintest <XPTAA folder> [openxr_loader.dll] [real | none | off <json> | ofxr <json>]   (which other layers are registered; "real" = this PC as it is)
// Loads the plugin as X-Plane would, works its menu, then opens OpenXR in the same process.
#include "share.h"
#include <openxr/openxr.h>
#include <cmath>
#include <cstring>
#include <share.h>
#include <string>
static int bad = 0;
static void expect(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok    " : "FAILED", what); if (!ok) ++bad; fflush(stdout); }
static std::string ini(const std::string& home, const char* key) {
    std::string s, p = home + "\\taa\\taa.ini"; FILE* f = nullptr; fopen_s(&f, p.c_str(), "r"); char b[256]; while (f && fgets(b, 256, f)) if (!strncmp(b, key, strlen(key))) s = b; if (f) fclose(f); while (!s.empty() && s.back() < 32) s.pop_back(); return s;
}
// The plugin reads the time through here, so its fades and delays can be skipped instead of waited for.
static DWORD g_skip = 0; static DWORD WINAPI clock_() { return GetTickCount() + g_skip; } static void skip(DWORD ms) { g_skip += ms; }
static bool hookClock(HMODULE m) {
    auto b = (BYTE*)m; auto& d = ((IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew))->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; void* want = (void*)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetTickCount");
    for (auto* i = (IMAGE_IMPORT_DESCRIPTOR*)(b + d.VirtualAddress); i->Name; ++i) for (auto* k = (void**)(b + i->FirstThunk); *k; ++k) if (*k == want) { DWORD o; VirtualProtect(k, 8, PAGE_READWRITE, &o); *k = (void*)clock_; VirtualProtect(k, 8, o, &o); return true; }
    return false;
}
int main(int argc, char** a) {
    std::string mode = argc > 3 ? a[3] : "real"; bool fake = mode != "real"; static char tk[96]; sprintf_s(tk, "%s_%lu", "Software\\XPTAA_selftest", GetCurrentProcessId()); HKEY key = nullptr;      // a stand-in registry, this process only
    if (fake) {
        RegCreateKeyExA(HKEY_CURRENT_USER, tk, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &key, nullptr);
        if (argc > 4) { HKEY l; DWORD v = mode == "off"; RegCreateKeyExA(key, "SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit", 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &l, nullptr); RegSetValueExA(l, a[4], 0, REG_DWORD, (BYTE*)&v, 4); RegCloseKey(l); }
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, key); RegOverridePredefKey(HKEY_CURRENT_USER, key);
    }
    DeleteFileA("fakesim\\Log.txt");      // left by an earlier run
    std::string home = a[1]; HMODULE x = LoadLibraryA("XPLM_64.dll"), p = LoadLibraryA((home + "\\64\\win.xpl").c_str()); if (!x || !p) { puts("plugin load FAILED"); return 1; } if (!hookClock(p)) { puts("clock FAILED"); return 1; }
    char n[256], s[256], d[256];
    auto tick = (float (*)())GetProcAddress(x, "FakeTick"); auto click = (bool (*)(const char*))GetProcAddress(x, "FakeClick"); auto cmd = (bool (*)(const char*))GetProcAddress(x, "FakeCommand"); auto show = (void (*)())GetProcAddress(x, "FakeShow");
    expect(((int (*)(char*, char*, char*))GetProcAddress(p, "XPluginStart"))(n, s, d) == 1, "plugin starts");
    expect(((int (*)())GetProcAddress(p, "XPluginEnable"))() == 1, "plugin enables");
    TaaShare* q = taaOpenShare(); float r = 0; for (int i = 0; i < 100; ++i) r = tick(); const TaaSample& v = q->ring[(q->count - 1) % 64];
    expect(r == -1.f && q->count == 100 && v.pos[0] == 12345.678 && v.psi == 270 && v.radius == 9 && v.external == 1, "aircraft movement is passed on");
    show();
    auto win = (int (*)())GetProcAddress(x, "FakeWindow"); auto at = (void (*)(int, int, int))GetProcAddress(x, "FakePanel"); auto picture = (bool (*)(const char*))GetProcAddress(x, "FakePicture"); auto msg = (void (*)(int, int, void*))GetProcAddress(p, "XPluginReceiveMessage");
    const char* item = "Show / hide panel (sharpness, picture)"; auto press = [&](int px, int py) { at(px, py, 1); at(px, py, 3); };
    expect(click(item) && win() == 5, "panel opens as a VR window"); expect(picture("panel.bmp"), "panel draws without OpenGL errors");
    press(350, 128); expect(q->wantSharp == 401 && ini(home, "sharpness") == "sharpness = 0.400", "+ button: 38.5% -> 40%, saved");
    press(44, 128); press(44, 128); expect(q->wantSharp == 301 && win() == 5, "- button twice: 30%, panel still open");
    at(200, 128, 1); expect(q->wantSharp == 501, "slider: pressing the middle gives 50% at once"); at(251, 90, 2); expect(q->wantSharp == 751 && ini(home, "sharpness") == "sharpness = 0.300", "dragging changes it live, not saved yet");
    at(900, 128, 2); expect(q->wantSharp == 1001, "dragging past the end stops at 100%"); at(-50, 128, 3); expect(q->wantSharp == 1 && ini(home, "sharpness") == "sharpness = 0.000", "release saves");
    at(200, 128, 2); expect(q->wantSharp == 1, "moving without pressing changes nothing"); expect(cmd("XPTAA/softer") && q->wantSharp == 1 && cmd("XPTAA/sharper") && q->wantSharp == 51, "sharper/softer commands and lower limit");
    auto wheel = (void (*)(int, int, int))GetProcAddress(x, "FakeWheel"); auto sun = (void (*)(float))GetProcAddress(x, "FakeSun"); const int row[5] = {316, 358, 400, 442, 484}; const char* kn[5] = {"brightness", "contrast", "shadows", "highlights", "vibrance"}; bool ok = true;
    auto near_ = [](float a, float b) { return fabsf(a - b) < .002f; }; auto isIni = [&](const std::string& k, int v) { return ini(home, k.c_str()) == k + " = " + std::to_string(v); };
    for (int i = 0; i < 5; ++i) { bool up = i == 2 || i == 3; at(372, row[i], 1); ok &= near_(q->pic[i], 1); at(156, row[i], 2); ok &= near_(q->pic[i], up ? 0.f : -1.f); at(318, row[i], 3); int v = up ? 75 : 50; ok &= near_(q->pic[i], v / 100.f) && isIni(kn[i], v) && q->picOn == 1; }
    expect(ok, "picture sliders: both ends, live and saved"); expect(q->wantSharp == 51, "and sharpness is left alone"); picture("panel-picture.bmp");
    at(266, row[0], 1); at(266, row[0], 3); expect(q->pic[0] == 0, "slider catches at 0"); wheel(266, row[1], -3); expect(near_(q->pic[1], .47f) && isIni("contrast", 47), "mouse wheel changes the slider under it");
    // day and night
    press(199, 226); expect(isIni("picture", 1) && near_(q->pic[1], .47f), "Night: starts from what was shown"); for (int i = 0; i < 5; ++i) tick(); expect(q->pic[1] > .1f, "and fades instead of jumping"); skip(3100); tick(); expect(q->pic[1] == 0, "night set reached after three seconds");
    at(318, row[2], 1); at(318, row[2], 3); expect(isIni("night_shadows", 75) && isIni("shadows", 75) && isIni("contrast", 47) && isIni("night_contrast", 0), "sliders change the night set only"); wheel(266, row[2], -20); expect(isIni("night_shadows", 55) && isIni("shadows", 75) && near_(q->pic[2], .55f), "and the day set stays");
    press(74, 226); skip(3100); tick(); expect(isIni("picture", 0) && near_(q->pic[2], .75f) && near_(q->pic[1], .47f), "Day brings its own values back");
    auto wait = [&] { skip(600); tick(); skip(3100); tick(); }; press(324, 226); wait(); expect(isIni("picture", 2) && near_(q->pic[2], .75f), "Auto with the sun up: day"); sun(-10); wait(); expect(near_(q->pic[2], .55f), "sun down: night"); picture("panel-night.bmp"); sun(-3); wait(); expect(near_(q->pic[2], .55f), "just around the limit: no change"); at(318, row[2], 1); sun(5); wait(); bool held = near_(q->pic[2], .75f) && isIni("night_shadows", 55); at(156, row[2], 2); held &= near_(q->pic[2], 0); at(318, row[2], 3); wheel(266, row[2], 0); expect(held && isIni("night_shadows", 75), "Auto waits while a slider is held"); skip(600); tick(); skip(3100); tick(); expect(near_(q->pic[2], .75f), "sunrise: day");
    expect(cmd("XPTAA/day_night") && isIni("picture", 1) && cmd("XPTAA/day_night") && isIni("picture", 0), "day/night command"); skip(3100); tick();
    press(105, 530); ok = true; for (int i = 0; i < 5; ++i) ok &= q->pic[i] == 0 && isIni(kn[i], 0); expect(ok && q->wantSharp == 51 && isIni("night_shadows", 75), "Reset picture: this set back to 0, the other set and sharpness kept");
    // ready-made pictures: pressing one again brings back what it replaced
    auto are = [&](const char* pre, int a, int b, int c, int d, int e) { int v[5] = {a, b, c, d, e}; bool k = true; for (int i = 0; i < 5; ++i) k &= isIni(std::string(pre) + kn[i], v[i]); return k; }; auto shown = [&](int a, int b, int c, int d, int e) { int v[5] = {a, b, c, d, e}; bool k = true; for (int i = 0; i < 5; ++i) k &= near_(q->pic[i], v[i] / 100.f); return k; };
    std::string night[5]; for (int i = 0; i < 5; ++i) night[i] = ini(home, ("night_" + std::string(kn[i])).c_str()); at(318, row[1], 1); at(318, row[1], 3);
    press(74, 270); expect(shown(0, 5, 20, 20, 8) && are("", 0, 5, 20, 20, 8), "Natural: live and saved"); press(199, 270); expect(shown(0, 15, 15, 15, 35), "Vivid"); press(324, 270); expect(shown(8, 0, 55, 15, 0) && are("", 8, 0, 55, 15, 0), "Bright cockpit"); picture("panel-look.bmp");
    press(324, 270); expect(shown(0, 50, 0, 0, 0) && are("", 0, 50, 0, 0, 0), "pressed again: your own values are back"); press(74, 270); wheel(266, row[1], 1); press(74, 270); press(74, 270); expect(shown(0, 6, 20, 20, 8), "a changed ready-made picture counts as your own");
    ok = true; for (int i = 0; i < 5; ++i) ok &= ini(home, ("night_" + std::string(kn[i])).c_str()) == night[i]; expect(ok && q->wantSharp == 51, "the night set and sharpness are left alone");
    // pictures for one aircraft
    auto plane = (void (*)(const char*))GetProcAddress(x, "FakePlane"); auto acf = [&](const char* k) { std::string s, p = home + "\\taa\\aircraft.ini"; FILE* f = nullptr; fopen_s(&f, p.c_str(), "r"); char b[512]; while (f && fgets(b, 512, f)) if (!strncmp(b, k, strlen(k))) s = b; if (f) fclose(f); while (!s.empty() && s.back() < 32) s.pop_back(); return s; };
    auto fly = [&](const char* p) { plane(p); msg(0, 102, nullptr); skip(3100); tick(); }; const char *c172 = "Cessna 172 SP/Cessna_172SP.acf", *f33 = "Thranda_F33 = Bonanza/F33 \xC3\xA9.acf"; const char* f33p = "C:\\X-Plane 12/Aircraft/Thranda_F33 = Bonanza/F33 \xC3\xA9.acf";
    expect(acf(c172).empty(), "no file entry until it is used"); press(294, 182); skip(3100); tick(); expect(shown(0, 6, 20, 20, 8) && acf(c172).find(" = 1 0 6 20 20 8 ") != std::string::npos, "This aircraft only: starts from the shared picture");
    at(318, row[0], 1); at(318, row[0], 3); expect(near_(q->pic[0], .5f) && are("", 0, 6, 20, 20, 8) && acf(c172).find(" = 1 50 6 20 20 8 ") != std::string::npos, "sliders change this aircraft, not the shared picture"); picture("panel-own.bmp");
    fly(f33p); expect(shown(0, 6, 20, 20, 8) && acf(f33).empty(), "another aircraft: shared picture"); press(294, 182); press(199, 270); expect(shown(0, 15, 15, 15, 35) && acf(f33).find(".acf = 1 0 15 15 15 35 ") != std::string::npos, "its own picture; odd characters in the name are fine");
    fly("C:\\X-Plane 12\\Aircraft\\Laminar Research\\Cessna 172 SP\\Cessna_172SP.acf"); expect(shown(50, 6, 20, 20, 8), "back in the first one: its own picture returns"); plane(f33p); msg(0, 102, (void*)3); expect(shown(50, 6, 20, 20, 8), "other people's aircraft change nothing");
    msg(0, 102, nullptr); tick(); expect(!near_(q->pic[1], .15f), "the change fades"); skip(3100); tick(); expect(shown(0, 15, 15, 15, 35), "and arrives"); press(105, 182); skip(3100); tick(); expect(shown(0, 6, 20, 20, 8) && acf(f33).find(".acf = 0 0 15 ") != std::string::npos, "All aircraft: shared again, own values remembered"); press(294, 182); skip(3100); tick(); expect(shown(0, 15, 15, 15, 35), "and they come back");
    at(318, row[0], 1); plane("C:\\X-Plane 12\\Aircraft\\New\\new.acf"); msg(0, 102, nullptr); at(156, row[0], 2); at(156, row[0], 3); expect(acf(f33).find(".acf = 1 50 15 ") != std::string::npos && are("", 0, 6, 20, 20, 8), "aircraft changed while a slider is held: saved for the old one, shared picture untouched");
    { FILE* f = nullptr; fopen_s(&f, (home + "\\taa\\aircraft.ini").c_str(), "a"); fputs("Bad/bad.acf = 1 20 x\nWild/wild.acf = 1 999 -999 -5 7 0 0 0 0 0 0\n", f); fclose(f); } fly("Bad/bad.acf"); expect(shown(0, 6, 20, 20, 8), "damaged line: shared picture"); fly("Aircraft/Wild/wild.acf"); expect(shown(100, -100, 0, 7, 0), "values out of range are limited");
    fly("C:/X-Plane 12/Aircraft/ ; Odd/x.acf"); press(294, 182); press(294, 182); fly("Bad/bad.acf"); fly("C:/X-Plane 12/Aircraft/ ; Odd/x.acf"); expect(acf("Odd/x.acf").find(" = 1 0 6 20 20 8 ") != std::string::npos, "folder name with a space and a semicolon in front");
    plane(""); msg(0, 102, nullptr); press(294, 182); expect(acf(" = ").empty(), "no aircraft known: button does nothing"); fly("C:\\X-Plane 12\\Aircraft\\Laminar Research\\Cessna 172 SP\\Cessna_172SP.acf"); press(105, 182); skip(3100); tick();
    // FSR and MSAA, from X-Plane's log
    CreateDirectoryA("fakesim", nullptr); auto drawn = (const char* (*)())GetProcAddress(x, "FakeDrawn"); auto simlog = [&](const char* m, const char* s) { FILE* f = nullptr; fopen_s(&f, "fakesim\\Log.txt", m); fputs(s, f); fclose(f); skip(2100); tick(); }; auto tip = [&] { picture("panel-tip.bmp"); return strstr(drawn(), "FSR is on and MSAA is off") != nullptr; };
#define SET "0:00:00.000 I/REN: Setting |"
    expect(!tip(), "no log lines: no warning"); simlog("w", "Log.txt for X-Plane\n" SET "FSR quality level read from prefs as 2.\n" SET "HDR anti-aliasing read from prefs as 0.\n" SET "FSR quality level read from prefs as 0.\n" SET "HDR anti-aliasing read from prefs as 1.\n"); expect(!tip(), "FSR on for the monitor only: no warning");
    const char* start = "Log.txt for X-Plane\n" SET "FSR quality level read from prefs as 0.\n" SET "HDR anti-aliasing read from prefs as 0.\n" SET "FSR quality level read from prefs as 1.\n" SET "HDR anti-aliasing read from prefs as ", *go = SET "FSR quality level set to 1.\n0:00:02.649 I/OXR: Session started successfully\n";
    simlog("w", "x\n"); simlog("w", (std::string(start) + "1.\n" + SET "HDR anti-aliasing set to 1.\n" + go).c_str()); expect(!tip(), "FSR with MSAA X2 in VR, monitor without MSAA: no warning"); simlog("w", "x\n"); simlog("w", (std::string(start) + "0.\n" + go).c_str()); expect(tip(), "FSR on, MSAA off in VR: warning");
    simlog("a", SET "FSR quality level set to 0.\n"); expect(!tip(), "FSR switched off: gone"); simlog("a", SET "FSR quality level set to 1.\n" SET "HDR anti-ali"); expect(tip(), "on again: back"); simlog("a", "asing set to 1.\n"); expect(!tip(), "MSAA on (line written in two pieces): gone"); simlog("a", SET "HDR anti-aliasing set to 0.\n"); expect(tip(), "MSAA off: back"); simlog("a", "0:20:17.819 I/OXR: Shutting down HMD\n" SET "FSR quality level set to 0.\n" SET "FSR quality level set to 1.\n0:30:00.000 I/OXR: Session started successfully\n"); expect(tip(), "leaving and entering VR again: still right"); simlog("a", SET "Enable FXAA set to 1.\n"); expect(!tip() && strstr(drawn(), "Turn FXAA off, it blurs"), "FXAA on as well: one text for both"); simlog("a", SET "FSR quality level set to 0.\n"); expect(!tip() && strstr(drawn(), "FXAA is on and blurs"), "only FXAA on: its own warning"); press(200, 38); tip(); expect(!strstr(drawn(), "FXAA"), "TAA off: no FXAA warning"); press(200, 38); simlog("a", SET "Enable FXAA set to 0.\n"); tip(); expect(!strstr(drawn(), "FXAA"), "FXAA off: gone"); simlog("a", SET "FSR quality level set to 1.\n"); expect(tip(), "FSR on: back"); press(200, 38); expect(!tip(), "TAA off: no warning"); press(200, 38);
    simlog("w", "x\n"); simlog("w", SET "Enable FXAA read from prefs as 1.\n" SET "Enable FXAA read from prefs as 0.\n"); tip(); expect(!strstr(drawn(), "FXAA"), "FXAA on for the monitor only: no warning"); simlog("w", "x\n"); simlog("w", SET "Enable FXAA read from prefs as 0.\n" SET "Enable FXAA read from prefs as 1.\n"); tip(); expect(strstr(drawn(), "FXAA is on and blurs") != nullptr, "FXAA on for VR: warning");
    { auto fx = [&](const char* s) { simlog("w", "x\n"); simlog("w", s); tip(); return strstr(drawn(), "FXAA is on and blurs") != nullptr; }; const std::string on = "0:00:01.914 I/OXR: Session started successfully\n", offl = "0:04:11.794 I/OXR: Shutting down HMD\n", R = SET "Enable FXAA read from prefs as ", S = SET "Enable FXAA set to ";
      expect(!fx((R + "1.\n" + R + "1.\n" + S + "0.\n" + on).c_str()), "FXAA switched off for VR before entering, monitor on: no warning");
      expect(!fx((R + "0.\n" + R + "1.\n" + on).c_str()), "the same with the monitor off, so nothing is logged: no warning");
      expect(fx((R + "0.\n" + R + "0.\n" + S + "1.\n" + on).c_str()), "FXAA switched on for VR before entering: warning");
      expect(!fx((R + "1.\n" + R + "0.\n" + S + "0.\n" + on + offl + S + "1.\n").c_str()), "leaving VR brings the monitor's FXAA back: not taken for VR");
      expect(!fx((R + "1.\n" + R + "0.\n" + S + "0.\n" + on + offl + S + "1.\n" + S + "0.\n" + on).c_str()), "and entering again: still off");
      // "separate VR settings" switched off in X-Plane: the monitor's settings count in VR, entering changes nothing, and the VR ones in the file are old
      expect(!fx((R + "0.\n" + R + "1.\n" + S + "1.\n" + S + "0.\n" + on).c_str()), "shared settings: FXAA off, an old VR value says on: no warning");
      expect(fx((R + "1.\n" + R + "0.\n" + on).c_str()), "shared settings: FXAA on, an old VR value says off: warning");
      expect(fx((R + "1.\n" + on).c_str()), "shared settings, no VR values in the log at all: warning"); expect(!fx((R + "0.\n" + on).c_str()), "and none with FXAA off");
      expect(fx((R + "0.\n" + on + offl + S + "1.\n" + on).c_str()), "shared settings: switched on on the monitor between two VR sessions: warning"); }
    simlog("w", "new\n"); expect(!tip(), "log started again: forgotten"); press(105, 530); press(294, 182); skip(3100); tick();
    // report: made with your own names planted in the logs
    char un[256]{}, cn[256]{}, up[512]{}; GetEnvironmentVariableA("USERNAME", un, 256); GetEnvironmentVariableA("COMPUTERNAME", cn, 256); GetEnvironmentVariableA("USERPROFILE", up, 512); CreateDirectoryA("fakesim", nullptr);
    { FILE* f = nullptr; fopen_s(&f, "fakesim\\Log.txt", "w"); fprintf(f, "Log.txt for X-Plane 12 test\nx I/OXR: Session started\n" SET "FSR quality level set to 2.\nprivate line about nothing\n[XPTAA] path %s\\Documents\\x and C:/Users/Some One/y\nXR_APILAYER_TEST on %s by %s\n", up, cn, un); fclose(f); }
    { FILE* f = nullptr; fopen_s(&f, (home + "\\taa\\taa.log").c_str(), "w"); for (int i = 0; i < 400; ++i) fprintf(f, i == 60 ? "00  HEADSET: Test Headset\n" : i == 200 ? "00  MASK: eye 0: none given\n" : i % 2 ? "00  SETTINGS: n%d\n" : "00  STATS: n%d\n", i); fclose(f); }
    press(294, 530); std::string rp; { FILE* f = nullptr; fopen_s(&f, (home + "\\VR-TAA-report.txt").c_str(), "rb"); char b[4096]; size_t k; while (f && (k = fread(b, 1, sizeof b, f)) > 0) rp.append(b, k); if (f) fclose(f); }
    auto low = [](std::string s) { for (char& c : s) c = (char)tolower(c); return s; }; std::string rl = low(rp); auto gone = [&](const std::string& s) { return s.size() < 3 || rl.find(low(s)) == std::string::npos; };
    expect(rp.find("Test Plane") != std::string::npos && rp.find("VR settings: FSR 2, MSAA unknown, FXAA unknown") != std::string::npos && rp.find("Picture: 50 6 20 20 8 (day, this aircraft only)") != std::string::npos && rp.find("X-Plane 12 test") != std::string::npos && rp.find("Setting |FSR quality level set to 2.") != std::string::npos && rp.find("I/OXR: Session started") != std::string::npos && rp.find("XR_APILAYER_TEST") != std::string::npos && rp.find("sharpness = ") != std::string::npos, "report has aircraft, versions, layers and settings");
    { size_t c = 0; for (size_t p = 0; (p = rp.find("SETTINGS:", p)) != std::string::npos; ++p) ++c; expect(c == 3 && rp.find("Test Headset") != std::string::npos && rp.find("MASK: eye 0") != std::string::npos && rp.find("STATS: n398") != std::string::npos, "long log: headset, mask and newest lines kept, slider lines left out"); }
    expect(gone(un) && gone(cn) && gone(up) && gone("Some One") && gone("private line") && rp.find("<user>") != std::string::npos, "report has no user name, computer name or other log lines"); picture("panel-report.bmp");
    press(200, 38); expect(q->wantActive == 1, "panel button turns TAA off"); picture("panel-off.bmp"); press(200, 38); expect(q->wantActive == 2, "and on again");
    expect(cmd("XPTAA/panel") && win() == -1 && cmd("XPTAA/panel") && win() == 5, "panel command hides and shows it"); msg(0, 110, nullptr); expect(win() == -1, "panel closes when leaving VR"); at(200, 128, 1); at(200, 128, 3);
    expect(click("TAA on") && q->wantActive == 1 && ini(home, "enabled") == "enabled = 0", "TAA off, saved");
    expect(cmd("XPTAA/toggle") && q->wantActive == 2 && ini(home, "enabled") == "enabled = 1", "TAA on by command, saved");
    q->wantActive = 0; q->active = 1; expect(click("TAA on") && q->wantActive == 2, "menu follows the keyboard shortcut");
    expect(ini(home, "blend_moving") == "blend_moving = 0.18", "other settings in the file are kept"); q->active = 0; q->wantActive = 0;
    // X-Plane set to SteamVR: in VR, but no OpenXR session in its log and no frames
    { auto vr = (void (*)(int))GetProcAddress(x, "FakeVr"); auto status = [&] { picture("panel-steamvr.bmp"); return std::string(drawn()); }; auto wrong = [&] { return status().find("Not active: choose OpenXR in X-Plane's VR Hardware settings") != std::string::npos; };
      auto wait10 = [&] { for (int i = 0; i < 6; ++i) { skip(2100); tick(); } }; const char *in = "0:00:01.914 I/OXR: Session started successfully\n", *out = "0:04:11.794 I/OXR: Shutting down HMD\n";
      vr(0); tick(); simlog("w", "x\n"); simlog("w", "Log.txt for X-Plane, SteamVR\n"); if (win() == -1) cmd("XPTAA/panel"); wait10(); expect(!wrong() && status().find("waiting for VR") != std::string::npos, "not in VR: still waiting for VR");
      vr(1); skip(600); tick(); skip(5000); tick(); expect(!wrong(), "VR just started: not said too early"); wait10(); expect(wrong(), "in VR without OpenXR: says to choose OpenXR");
      q->active = 2; q->noDepth = 1; skip(600); tick(); expect(wrong(), "also after an OpenXR session earlier on"); q->noDepth = 0;
      ++q->frames; skip(600); tick(); expect(!wrong(), "frames arrive: gone"); q->active = 0; vr(0); skip(4000); tick(); expect(!wrong(), "VR ended: gone");
      simlog("a", in); vr(1); wait10(); wait10(); expect(!wrong(), "OpenXR running but no frames yet: not said"); simlog("a", out); wait10(); expect(wrong(), "OpenXR ended, VR still on: said again");
      simlog("w", in); vr(0); skip(600); tick(); }
    show();
    if (argc > 2) {
        HMODULE m = LoadLibraryA(a[2]); auto g = m ? (PFN_xrGetInstanceProcAddr)GetProcAddress(m, "xrGetInstanceProcAddr") : nullptr; if (!g) { puts("no loader"); return 1; }
        PFN_xrCreateInstance c = nullptr; g(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction*)&c); const char* e[] = {"XR_KHR_D3D11_enable"};
        XrInstanceCreateInfo i{XR_TYPE_INSTANCE_CREATE_INFO}; strcpy_s(i.applicationInfo.applicationName, "plugintest"); i.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34); i.enabledExtensionCount = 1; i.enabledExtensionNames = e;
        XrInstance h = XR_NULL_HANDLE; expect(c(&i, &h) == XR_SUCCESS, "OpenXR starts"); expect(GetModuleHandleA("taa.dll") != nullptr, "TAA layer loaded without the launcher");
        std::string lg; { FILE* f = _fsopen((home + "\\taa\\taa.log").c_str(), "r", _SH_DENYNO); char b[512]; while (f && fgets(b, 512, f)) lg += b; if (f) fclose(f); }
        auto has = [&](const char* s) { return lg.find(s) != std::string::npos; }; bool of = has("NEXT LAYER after TAA: XR_APILAYER_OFXRBridge"), vx = has("NEXT LAYER after TAA: XR_APILAYER_DIENERTECH_VECTORXR"), vm = GetModuleHandleA("XR_APILAYER_DIENERTECH_VECTORXR.dll") != nullptr;
        if (mode == "real") expect(vx && vm && has("the depth"), "VectorXR loaded, after TAA, and gets the depth"); else if (mode == "ofxr") expect(of && !vx && !vm, "OFXR loaded, after TAA"); else expect(!of && !vx && !vm && !has("NEXT LAYER"), mode == "off" ? "VectorXR switched off in its app: TAA alone" : "nothing else registered: TAA alone");
        if (h) { PFN_xrDestroyInstance k = nullptr; g(h, "xrDestroyInstance", (PFN_xrVoidFunction*)&k); k(h); }
    }
    ((void (*)())GetProcAddress(p, "XPluginDisable"))(); ((void (*)())GetProcAddress(p, "XPluginStop"))();
    if (fake) { RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr); RegOverridePredefKey(HKEY_CURRENT_USER, nullptr); RegCloseKey(key); RegDeleteTreeA(HKEY_CURRENT_USER, tk); }
    printf("plugin test: %s\n", bad ? "FAILED" : "all passed"); return bad;
}
