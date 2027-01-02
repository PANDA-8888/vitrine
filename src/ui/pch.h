#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h> // before windows.h, which would bring the first version
#include <windows.h>
#include <windowsx.h>
#include <unknwn.h>
#include <objbase.h>
#include <d2d1_3.h>
#include <d3d11_1.h>
#include <dxgi1_3.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <uiautomation.h>

#include <winrt/windows.foundation.h>
#include <winrt/windows.foundation.collections.h>
#include <winrt/windows.foundation.numerics.h>
#include <winrt/windows.graphics.directx.h>
#include <winrt/windows.graphics.effects.h>
#include <winrt/windows.system.h>
#include <winrt/windows.ui.h>
#include <winrt/windows.ui.composition.h>
#include <winrt/windows.ui.composition.desktop.h>
#include <winrt/windows.ui.viewmanagement.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>
