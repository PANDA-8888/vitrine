// The handful of classic COM interfaces that connect Windows.UI.Composition to Win32 and
// Direct2D. Declared here so that builds do not pull in the very large ABI headers.
#pragma once
#include <windows.h>
#include <unknwn.h>
#include <d2d1_1.h>

#ifdef __MINGW32__
#define VT_INTERFACE(name, guid) struct name
#define VT_UUID(name, ...) __CRT_UUID_DECL(name, __VA_ARGS__)
#else
#define VT_INTERFACE(name, guid) struct __declspec(uuid(guid)) __declspec(novtable) name
#define VT_UUID(name, ...)
#endif

namespace vt::abi {

VT_INTERFACE(ICompositorDesktopInterop, "29E691FA-4567-4DCA-B319-D0F207EB6807") : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateDesktopWindowTarget(HWND hwnd, BOOL topmost, void** target) = 0;
    virtual HRESULT STDMETHODCALLTYPE EnsureOnThread(DWORD threadId) = 0;
};

VT_INTERFACE(ICompositorInterop, "25297D5C-3AD4-4C9C-B5CF-E36A38512330") : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateCompositionSurfaceForHandle(HANDLE swapChain, void** surface) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCompositionSurfaceForSwapChain(IUnknown* swapChain, void** surface) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateGraphicsDevice(IUnknown* renderingDevice, void** device) = 0;
};

VT_INTERFACE(ICompositionGraphicsDeviceInterop, "A116FF71-F8BF-4C8A-9C98-70779A32A9C8") : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetRenderingDevice(IUnknown** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetRenderingDevice(IUnknown* value) = 0;
};

VT_INTERFACE(ICompositionDrawingSurfaceInterop, "FD04E6E3-FE0C-4C3C-AB19-A07601A576EE") : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE BeginDraw(const RECT* updateRect, REFIID iid, void** updateObject, POINT* offset) = 0;
    virtual HRESULT STDMETHODCALLTYPE EndDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE Resize(SIZE sizePixels) = 0;
    virtual HRESULT STDMETHODCALLTYPE Scroll(const RECT* scrollRect, const RECT* clipRect, int dx, int dy) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResumeDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE SuspendDraw() = 0;
};

enum class PropertyMapping { Unknown, Direct, VectorX, VectorY, VectorZ, VectorW, RectToVector4, RadiansToDegrees, ColorMatrixAlphaMode, ColorToVector3, ColorToVector4 };

VT_INTERFACE(IGraphicsEffectD2D1Interop, "2FC57384-A068-44D7-A331-30982FCF7177") : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR name, UINT* index, PropertyMapping* mapping) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UINT index, void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSource(UINT index, void** source) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) = 0;
};

} // namespace vt::abi

VT_UUID(vt::abi::ICompositorDesktopInterop, 0x29E691FA, 0x4567, 0x4DCA, 0xB3, 0x19, 0xD0, 0xF2, 0x07, 0xEB, 0x68, 0x07)
VT_UUID(vt::abi::ICompositorInterop, 0x25297D5C, 0x3AD4, 0x4C9C, 0xB5, 0xCF, 0xE3, 0x6A, 0x38, 0x51, 0x23, 0x30)
VT_UUID(vt::abi::ICompositionGraphicsDeviceInterop, 0xA116FF71, 0xF8BF, 0x4C8A, 0x9C, 0x98, 0x70, 0x77, 0x9A, 0x32, 0xA9, 0xC8)
VT_UUID(vt::abi::ICompositionDrawingSurfaceInterop, 0xFD04E6E3, 0xFE0C, 0x4C3C, 0xAB, 0x19, 0xA0, 0x76, 0x01, 0xA5, 0x76, 0xEE)
VT_UUID(vt::abi::IGraphicsEffectD2D1Interop, 0x2FC57384, 0xA068, 0x44D7, 0xA3, 0x31, 0x30, 0x98, 0x2F, 0xCF, 0x71, 0x77)
