#pragma once
#include "window.h"
namespace vt {
winrt::com_ptr<IRawElementProviderSimple> createProvider(Window& w, std::shared_ptr<bool> alive);
void notifyFocus(Window& w, std::shared_ptr<bool> alive, const std::string& id);
}
