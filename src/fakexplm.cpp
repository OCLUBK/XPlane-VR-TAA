// Stand-in for XPLM_64.dll: lets the plugin be loaded, ticked and clicked without X-Plane.
#define _CRT_SECURE_NO_WARNINGS
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define API extern "C" __declspec(dllexport)
struct Desc { int size; int phase; float (*fn)(float, float, int, void*); void* ref; };
static Desc g; static bool on; static char names[64][80]; static int n;
API void* XPLMFindDataRef(const char* s) { strcpy_s(names[n], s); return names[n++]; }
API double XPLMGetDatad(void* r) { return strstr((char*)r, "local_x") ? 12345.678 : 1; }
static float sun = 20; API void FakeSun(float d) { sun = d; }
API float XPLMGetDataf(void* r) { return strstr((char*)r, "position/psi") ? 270.f : strstr((char*)r, "size_z") ? 9.f : strstr((char*)r, "sun_pitch") ? sun : 2.f; }
API int XPLMGetDatab(void* r, void* o, int, int n) { if (strstr((char*)r, "acf_ui_name")) strcpy_s((char*)o, n, "Test Plane"); return 10; }
API void XPLMGetSystemPath(char* p) { strcpy(p, "fakesim\\"); }
static int vr = 1; API void FakeVr(int on) { vr = on; }
API int XPLMGetDatai(void* r) { return r && !strcmp((const char*)r, "sim/graphics/VR/enabled") ? vr : 1; }
static char plane[512] = "C:\\X-Plane 12\\Aircraft\\Laminar Research\\Cessna 172 SP\\Cessna_172SP.acf"; API void FakePlane(const char* p) { strcpy(plane, p); }
API void XPLMGetNthAircraftModel(int, char* f, char* p) { strcpy(p, plane); const char* s = strrchr(plane, 92); strcpy(f, s ? s + 1 : plane); }
API void* XPLMCreateFlightLoop(Desc* d) { g = *d; return &g; }
API void XPLMDestroyFlightLoop(void*) { on = false; }
API void XPLMScheduleFlightLoop(void*, float i, int) { on = i == -1.f; }
API void XPLMDebugString(const char* s) { fputs(s, stdout); fflush(stdout); }
API float FakeTick() { return on && g.size == 24 && g.phase == 1 ? g.fn(0, 0, 0, g.ref) : 99.f; }

typedef void (*MenuFn)(void*, void*); typedef int (*CmdFn)(void*, int, void*);
struct Item { std::string name; void* ref; int check = 0; bool enabled = true; void* sub = nullptr; };
struct Menu { std::vector<Item> items; MenuFn fn = nullptr; void* ref = nullptr; };
static Menu root; struct Cmd { std::string name; CmdFn fn = nullptr; void* ref = nullptr; }; static std::vector<Cmd*> cmds;
API void* XPLMFindPluginsMenu() { return &root; }
API int XPLMAppendMenuItem(void* m, const char* s, void* r, int) { auto& v = ((Menu*)m)->items; Item i; i.name = s; i.ref = r; v.push_back(i); return (int)v.size() - 1; }
API void XPLMAppendMenuSeparator(void* m) { XPLMAppendMenuItem(m, "----", nullptr, 0); }
API void* XPLMCreateMenu(const char*, void* p, int i, MenuFn f, void* r) { auto* m = new Menu; m->fn = f; m->ref = r; ((Menu*)p)->items.at(i).sub = m; return m; }
API void XPLMDestroyMenu(void*) {}
API void XPLMSetMenuItemName(void* m, int i, const char* s, int) { ((Menu*)m)->items.at(i).name = s; }
API void XPLMCheckMenuItem(void* m, int i, int c) { ((Menu*)m)->items.at(i).check = c; }
API void XPLMEnableMenuItem(void* m, int i, int e) { ((Menu*)m)->items.at(i).enabled = e != 0; }
API void* XPLMCreateCommand(const char* s, const char*) { auto* c = new Cmd; c->name = s; cmds.push_back(c); return c; }
API void XPLMRegisterCommandHandler(void* c, CmdFn f, int, void* r) { ((Cmd*)c)->fn = f; ((Cmd*)c)->ref = r; }
API void XPLMUnregisterCommandHandler(void* c, CmdFn, int, void*) { ((Cmd*)c)->fn = nullptr; }
static bool click(Menu* m, const char* s) { for (auto& i : m->items) { if (i.name == s && i.enabled && !i.sub) { m->fn(m->ref, i.ref); return true; } if (i.sub && click((Menu*)i.sub, s)) return true; } return false; }
API bool FakeClick(const char* s) { return click(&root, s); }
API bool FakeCommand(const char* s) { for (auto* c : cmds) if (c->name == s && c->fn) { c->fn(c, 0, c->ref); c->fn(c, 1, c->ref); c->fn(c, 2, c->ref); return true; } return false; }
static void show(Menu* m, int d) { for (auto& i : m->items) { printf("  %*s%s %s%s\n", d * 4, "", i.check == 2 ? "[x]" : i.check == 1 ? "[ ]" : "   ", i.name.c_str(), i.enabled ? "" : "  (greyed)"); if (i.sub) show((Menu*)i.sub, d + 1); } }
API void FakeShow() { show(&root, 0); fflush(stdout); }

// One window, one text renderer good enough to look at the layout.
#include <windows.h>
#include <GL/gl.h>
struct Win { int size, l, t, r, b, vis; void (*draw)(void*, void*); int (*click)(void*, int, int, int, void*); void* key; void* cursor; int (*wheel)(void*, int, int, int, int, void*); void* ref; int deco, layer; void* rc; };
static Win win; static bool winOpen; static int winMode = -1; static HDC dc;
API void* XPLMCreateWindowEx(Win* w) { if (w->size != sizeof(Win)) return nullptr; win = *w; winOpen = true; return &win; }
API void XPLMDestroyWindow(void*) { winOpen = false; }
API void XPLMGetWindowGeometry(void*, int* l, int* t, int* r, int* b) { *l = win.l; *t = win.t; *r = win.r; *b = win.b; }
API int XPLMGetWindowIsVisible(void*) { return winOpen && win.vis; }
API void XPLMSetWindowPositioningMode(void*, int m, int) { winMode = m; }
API void XPLMSetWindowTitle(void*, const char*) {}
API void XPLMSetWindowResizingLimits(void*, int, int, int, int) {}
API void XPLMSetWindowGeometry(void*, int l, int t, int r, int b) { win.l = l; win.t = t; win.r = r; win.b = b; }
API int XPLMWindowIsInVR(void*) { return winMode == 5; }
static bool stuck = false; API void FakeStuck(bool s) { stuck = s; }
API void XPLMSetWindowGeometryVR(void*, int w, int h) { if (stuck) return; win.r = win.l + w; win.b = win.t - h; }
API int FakeSize() { return (win.r - win.l) * 10000 + win.t - win.b; }
API void FakeHover(int x, int y) { ((int (*)(void*, int, int, void*))win.cursor)(&win, win.l + x, win.t - y, win.ref); }
API void XPLMGetScreenBoundsGlobal(int* l, int* t, int* r, int* b) { *l = 0; *t = 1080; *r = 1920; *b = 0; }
API void XPLMSetGraphicsState(int, int, int, int, int, int, int) {}
API float XPLMMeasureString(int, const char* s, int n) { SIZE z{}; if (dc) GetTextExtentPoint32A(dc, s, n, &z); return (float)z.cx; }
static std::string drawn; API const char* FakeDrawn() { return drawn.c_str(); }
API void XPLMDrawString(float* c, int x, int y, const char* s, int*, int) { drawn += s; drawn += "|"; glColor3fv(c); glRasterPos2i(x, y); glListBase(1000); glCallLists((int)strlen(s), GL_UNSIGNED_BYTE, s); }
API int FakeWindow() { return winOpen ? winMode : -1; }
API void FakePanel(int x, int y, int phase) { win.click(&win, win.l + x, win.t - y, phase, win.ref); }   // from the top left corner
API void FakeWheel(int x, int y, int clicks) { win.wheel(&win, win.l + x, win.t - y, 0, clicks, win.ref); }
API bool FakePicture(const char* path) {      // software OpenGL into a bitmap
    int W = win.r - win.l, H = win.t - win.b; dc = CreateCompatibleDC(nullptr); BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, H, 1, 32, BI_RGB}; void* px; HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, nullptr, 0); SelectObject(dc, bm);
    SelectObject(dc, CreateFontA(-15, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, ANTIALIASED_QUALITY, 0, "Segoe UI")); PIXELFORMATDESCRIPTOR f{sizeof f, 1, PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL, PFD_TYPE_RGBA, 32};
    SetPixelFormat(dc, ChoosePixelFormat(dc, &f), &f); HGLRC g = wglCreateContext(dc); if (!wglMakeCurrent(dc, g)) return false; wglUseFontBitmapsA(dc, 0, 255, 1000);
    glViewport(0, 0, W, H); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(win.l, win.r, win.b, win.t, -1, 1); glClearColor(.08f, .09f, .11f, 1); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_CULL_FACE); glFrontFace(GL_CW); glCullFace(GL_BACK); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    drawn.clear(); win.draw(&win, win.ref); glFinish(); GdiFlush(); bool clean = glGetError() == 0; wglMakeCurrent(nullptr, nullptr); wglDeleteContext(g); dc = nullptr;
    FILE* o = nullptr; fopen_s(&o, path, "wb"); if (!o) return false; BITMAPFILEHEADER h{0x4D42, (DWORD)(54 + W * H * 4), 0, 0, 54}; fwrite(&h, 14, 1, o); fwrite(&bi.bmiHeader, 40, 1, o); fwrite(px, 4, W * H, o); fclose(o); return clean;
}