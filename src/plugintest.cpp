// usage: plugintest <XPTAA folder> [openxr_loader.dll] [real | none | off <json> | ofxr <json>]   (which other layers are registered; "real" = this PC as it is)
// Loads the plugin as X-Plane would, works its menu, then opens OpenXR in the same process.
#include "share.h"
#include <openxr/openxr.h>
#include <cstring>
#include <share.h>
#include <string>
static int bad = 0;
static void expect(bool ok, const char* what) { printf("  %s %s\n", ok ? "ok    " : "FAILED", what); if (!ok) ++bad; fflush(stdout); }
static std::string ini(const std::string& home, const char* key) {
    std::string s, p = home + "\\taa\\taa.ini"; FILE* f = nullptr; fopen_s(&f, p.c_str(), "r"); char b[256]; while (f && fgets(b, 256, f)) if (!strncmp(b, key, strlen(key))) s = b; if (f) fclose(f); while (!s.empty() && s.back() < 32) s.pop_back(); return s;
}
int main(int argc, char** a) {
    std::string mode = argc > 3 ? a[3] : "real"; bool fake = mode != "real"; const char* tk = "Software\\XPTAA_selftest"; HKEY key = nullptr;      // a stand-in registry, this process only
    if (fake) {
        RegCreateKeyExA(HKEY_CURRENT_USER, tk, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &key, nullptr);
        if (argc > 4) { HKEY l; DWORD v = mode == "off"; RegCreateKeyExA(key, "SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit", 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &l, nullptr); RegSetValueExA(l, a[4], 0, REG_DWORD, (BYTE*)&v, 4); RegCloseKey(l); }
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, key); RegOverridePredefKey(HKEY_CURRENT_USER, key);
    }
    std::string home = a[1]; HMODULE x = LoadLibraryA("XPLM_64.dll"), p = LoadLibraryA((home + "\\64\\win.xpl").c_str()); if (!x || !p) { puts("plugin load FAILED"); return 1; }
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
    auto wheel = (void (*)(int, int, int))GetProcAddress(x, "FakeWheel"); const int row[5] = {184, 226, 268, 310, 352}; const char* kn[5] = {"brightness", "contrast", "shadows", "highlights", "vibrance"}; bool ok = true;
    for (int i = 0; i < 5; ++i) { q->wantPic[i] = 0; at(372, row[i], 1); ok &= q->wantPic[i] == 201; at(156, row[i], 2); ok &= q->wantPic[i] == (i == 2 || i == 3 ? 101 : 1); at(318, row[i], 3); int v = i == 2 || i == 3 ? 75 : 50; ok &= q->wantPic[i] == 101 + v && ini(home, kn[i]) == std::string(kn[i]) + " = " + std::to_string(v); }
    expect(ok, "picture sliders: both ends, live and saved"); expect(q->wantSharp == 51, "and sharpness is left alone"); picture("panel-picture.bmp");
    at(266, row[0], 1); at(266, row[0], 3); expect(q->wantPic[0] == 101, "slider catches at 0"); wheel(266, row[1], -3); expect(q->wantPic[1] == 148 && ini(home, "contrast") == "contrast = 47", "mouse wheel changes the slider under it");
    press(264, 398); ok = true; for (int i = 0; i < 5; ++i) ok &= q->wantPic[i] == 101 && ini(home, kn[i]) == std::string(kn[i]) + " = 0"; expect(ok && q->wantSharp == 51, "Reset picture: all five back to 0, sharpness kept");
    press(200, 38); expect(q->wantActive == 1, "panel button turns TAA off"); picture("panel-off.bmp"); press(200, 38); expect(q->wantActive == 2, "and on again");
    expect(cmd("XPTAA/panel") && win() == -1 && cmd("XPTAA/panel") && win() == 5, "panel command hides and shows it"); msg(0, 110, nullptr); expect(win() == -1, "panel closes when leaving VR"); at(200, 128, 1); at(200, 128, 3);
    expect(click("TAA on") && q->wantActive == 1 && ini(home, "enabled") == "enabled = 0", "TAA off, saved");
    expect(cmd("XPTAA/toggle") && q->wantActive == 2 && ini(home, "enabled") == "enabled = 1", "TAA on by command, saved");
    q->wantActive = 0; q->active = 1; expect(click("TAA on") && q->wantActive == 2, "menu follows the keyboard shortcut");
    expect(ini(home, "blend_moving") == "blend_moving = 0.18", "other settings in the file are kept"); q->active = 0; q->wantActive = 0;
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
