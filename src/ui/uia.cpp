// UI Automation for every Vitrine window, generated from the painted control list.
#include "uia.h"

namespace vt {
namespace {

using winrt::com_ptr;

struct Node : winrt::implements<Node, IRawElementProviderSimple, IRawElementProviderFragment, IRawElementProviderFragmentRoot, IInvokeProvider, IToggleProvider,
                                IRangeValueProvider, IValueProvider> {
    Window* w;
    std::weak_ptr<bool> alive;
    std::string id; // empty for the window itself
    Node(Window& win, std::weak_ptr<bool> a, std::string i) : w(&win), alive(std::move(a)), id(std::move(i)) {}

    bool ok() const { auto a = alive.lock(); return a && *a && w->hwnd; }
    const Control* ctl() const { return ok() ? w->find(id) : nullptr; }
    auto sibling(const std::string& i) const { return winrt::make<Node>(*w, alive, i); }

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* o) noexcept override {
        *o = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID p, IUnknown** out) noexcept override {
        *out = nullptr;
        auto* c = ctl();
        if (!c) return S_OK;
        bool give = (p == UIA_InvokePatternId && c->click && c->role != Role::Toggle) || (p == UIA_TogglePatternId && c->role == Role::Toggle) ||
                    (p == UIA_RangeValuePatternId && c->role == Role::Slider) || (p == UIA_ValuePatternId && c->role == Role::Edit);
        if (give) { *out = static_cast<IRawElementProviderSimple*>(this); AddRef(); }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID p, VARIANT* v) noexcept override {
        VariantInit(v);
        if (!ok()) return UIA_E_ELEMENTNOTAVAILABLE;
        auto str = [&](const std::wstring& s) { v->vt = VT_BSTR; v->bstrVal = SysAllocString(s.c_str()); };
        auto flag = [&](bool b) { v->vt = VT_BOOL; v->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; };
        auto* c = ctl();
        if (!c) {
            if (id.empty() && p == UIA_ControlTypePropertyId) { v->vt = VT_I4; v->lVal = UIA_WindowControlTypeId; }
            return S_OK;
        }
        switch (p) {
        case UIA_ControlTypePropertyId: {
            static const std::map<Role, long> types = { { Role::Button, UIA_ButtonControlTypeId }, { Role::MenuItem, UIA_MenuItemControlTypeId }, { Role::Toggle, UIA_CheckBoxControlTypeId },
                { Role::Slider, UIA_SliderControlTypeId }, { Role::Text, UIA_TextControlTypeId }, { Role::Edit, UIA_EditControlTypeId }, { Role::ListItem, UIA_ListItemControlTypeId },
                { Role::Tab, UIA_TabItemControlTypeId }, { Role::Group, UIA_GroupControlTypeId } };
            v->vt = VT_I4;
            v->lVal = types.at(c->role);
            break;
        }
        case UIA_NamePropertyId: str(c->name.empty() ? c->tip : c->name); break;
        case UIA_AutomationIdPropertyId: str(widen(c->id)); break;
        case UIA_HelpTextPropertyId: if (!c->value.empty()) str(c->value); break;
        case UIA_IsEnabledPropertyId: flag(c->enabled); break;
        case UIA_IsKeyboardFocusablePropertyId: flag(c->focusable); break;
        case UIA_HasKeyboardFocusPropertyId: flag(w->focus == c->id && GetForegroundWindow() == w->hwnd); break;
        case UIA_IsControlElementPropertyId: case UIA_IsContentElementPropertyId: flag(true); break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override {
        *out = nullptr;
        return id.empty() && ok() ? UiaHostProviderFromHwnd(w->hwnd, out) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection d, IRawElementProviderFragment** out) noexcept override {
        *out = nullptr;
        if (!ok()) return UIA_E_ELEMENTNOTAVAILABLE;
        auto& cs = w->controls();
        auto give = [&](const std::string& i) { *out = sibling(i).as<IRawElementProviderFragment>().detach(); };
        if (id.empty()) {
            if (!cs.empty() && d == NavigateDirection_FirstChild) give(cs.front().id);
            if (!cs.empty() && d == NavigateDirection_LastChild) give(cs.back().id);
            return S_OK;
        }
        if (d == NavigateDirection_Parent) { give(""); return S_OK; }
        for (size_t i = 0; i < cs.size(); ++i) if (cs[i].id == id) {
            if (d == NavigateDirection_NextSibling && i + 1 < cs.size()) give(cs[i + 1].id);
            if (d == NavigateDirection_PreviousSibling && i > 0) give(cs[i - 1].id);
            break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) noexcept override {
        *out = nullptr;
        if (id.empty()) return S_OK;
        int v[] = { UiaAppendRuntimeId, static_cast<int>(std::hash<std::string>{}(id) & 0x7FFFFFFF) };
        *out = SafeArrayCreateVector(VT_I4, 0, 2);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 2; ++i) SafeArrayPutElement(*out, &i, &v[i]);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* r) noexcept override {
        *r = {};
        auto* c = ctl();
        if (!c) return S_OK;
        RECT s = w->toScreen(c->r);
        *r = { static_cast<double>(s.left), static_cast<double>(s.top), static_cast<double>(s.right - s.left), static_cast<double>(s.bottom - s.top) };
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept override { *out = nullptr; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetFocus() noexcept override { if (auto* c = ctl()) { SetForegroundWindow(w->hwnd); w->setFocus(c->id); } return S_OK; }
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept override {
        *out = nullptr;
        if (!ok()) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = sibling("").as<IRawElementProviderFragmentRoot>().detach();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) noexcept override {
        *out = nullptr;
        if (!ok()) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT p{ static_cast<LONG>(x), static_cast<LONG>(y) };
        ScreenToClient(w->hwnd, &p);
        if (auto* c = w->at(p.x / w->scale, p.y / w->scale)) *out = sibling(c->id).as<IRawElementProviderFragment>().detach();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) noexcept override {
        *out = nullptr;
        if (ok() && w->find(w->focus)) *out = sibling(w->focus).as<IRawElementProviderFragment>().detach();
        return S_OK;
    }

    // Actions are posted so that the automation client is not blocked by what they open.
    HRESULT later(std::function<void(Window&)> f) {
        if (!ok()) return UIA_E_ELEMENTNOTAVAILABLE;
        post([win = w, a = alive, f = std::move(f)] { auto p = a.lock(); if (p && *p) f(*win); });
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke() noexcept override { return later([i = id](Window& win) { win.activate(i); }); }
    HRESULT STDMETHODCALLTYPE Toggle() noexcept override { return Invoke(); }
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* s) noexcept override { auto* c = ctl(); *s = c && c->on ? ToggleState_On : ToggleState_Off; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetValue(double v) noexcept override {
        return later([i = id, v](Window& win) { if (auto* c = win.find(i); c && c->change) { auto f = c->change; f(std::clamp(static_cast<float>(v), c->min, c->max)); } });
    }
    HRESULT STDMETHODCALLTYPE get_Value(double* v) noexcept override { auto* c = ctl(); *v = c ? c->number : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* v) noexcept override { *v = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Maximum(double* v) noexcept override { auto* c = ctl(); *v = c ? c->max : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Minimum(double* v) noexcept override { auto* c = ctl(); *v = c ? c->min : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* v) noexcept override { auto* c = ctl(); *v = c ? c->step * 4 : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* v) noexcept override { auto* c = ctl(); *v = c ? c->step : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR s) noexcept override {
        return later([i = id, t = std::wstring(s ? s : L"")](Window& win) {
            if (!win.find(i)) return;
            win.setFocus(i);
            win.paintNow();
            if (win.editing) { win.editing->set(t); win.editNotify(); }
        });
    }
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* v) noexcept override { auto* c = ctl(); *v = SysAllocString(c ? c->value.c_str() : L""); return S_OK; }
};

} // namespace

com_ptr<IRawElementProviderSimple> createProvider(Window& w, std::shared_ptr<bool> alive) {
    return winrt::make<Node>(w, alive, std::string());
}

void notifyFocus(Window& w, std::shared_ptr<bool> alive, const std::string& id) {
    if (!UiaClientsAreListening()) return;
    auto n = winrt::make<Node>(w, alive, id);
    UiaRaiseAutomationEvent(n.as<IRawElementProviderSimple>().get(), UIA_AutomationFocusChangedEventId);
}

} // namespace vt
