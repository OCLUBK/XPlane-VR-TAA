#include <windows.h>
#include <openxr/openxr.h>
#include <cstdio>
#include <cstring>
int main(int, char** a) {
    HMODULE m = LoadLibraryA(a[1]); auto g = m ? (PFN_xrGetInstanceProcAddr)GetProcAddress(m, "xrGetInstanceProcAddr") : nullptr; if (!g) { puts("no loader"); return 1; }
    PFN_xrCreateInstance c = nullptr; g(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction*)&c);
    const char* e[] = {"XR_KHR_D3D11_enable"}; XrInstanceCreateInfo i{XR_TYPE_INSTANCE_CREATE_INFO}; strcpy_s(i.applicationInfo.applicationName, "ordertest"); i.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34); i.enabledExtensionCount = 1; i.enabledExtensionNames = e;
    XrInstance x = XR_NULL_HANDLE; XrResult r = c(&i, &x); printf("xrCreateInstance %d\n", r); fflush(stdout);
    if (r == XR_SUCCESS) { PFN_xrDestroyInstance d = nullptr; g(x, "xrDestroyInstance", (PFN_xrVoidFunction*)&d); printf("xrDestroyInstance %d\n", d(x)); }
    return 0;
}
