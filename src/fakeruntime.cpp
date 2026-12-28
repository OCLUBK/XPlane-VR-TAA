// Minimal OpenXR runtime: enough for xrCreateInstance, so the real loader's layer order can be checked.
#define XR_USE_PLATFORM_WIN32
#include <windows.h>
#include <d3d11.h>
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>
#include <cstring>
#define F(n) static XrResult XRAPI_CALL n
F(exts)(const char*, uint32_t cap, uint32_t* n, XrExtensionProperties* p) { const char* e[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME, XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME}; *n = 2; if (cap >= 2) for (int i = 0; i < 2; ++i) { strcpy_s(p[i].extensionName, e[i]); p[i].extensionVersion = 5; } return XR_SUCCESS; }
F(create)(const XrInstanceCreateInfo*, XrInstance* i) { *i = (XrInstance)1; return XR_SUCCESS; }
F(destroy)(XrInstance) { return XR_SUCCESS; }
F(props)(XrInstance, XrInstanceProperties* p) { strcpy_s(p->runtimeName, "fake"); p->runtimeVersion = 1; return XR_SUCCESS; }
F(any)() { return XR_ERROR_RUNTIME_FAILURE; }
F(gipa)(XrInstance i, const char* n, PFN_xrVoidFunction* f) {
#define M(a, b) if (!strcmp(n, a)) { *f = (PFN_xrVoidFunction)b; return XR_SUCCESS; }
    M("xrEnumerateInstanceExtensionProperties", exts) M("xrCreateInstance", create) M("xrDestroyInstance", destroy) M("xrGetInstanceProperties", props) M("xrGetInstanceProcAddr", gipa)
    if (i == XR_NULL_HANDLE) { *f = nullptr; return XR_ERROR_HANDLE_INVALID; } *f = (PFN_xrVoidFunction)any; return XR_SUCCESS; }
extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo*, XrNegotiateRuntimeRequest* r) { r->runtimeInterfaceVersion = 1; r->runtimeApiVersion = XR_MAKE_VERSION(1, 0, 34); r->getInstanceProcAddr = gipa; return XR_SUCCESS; }
