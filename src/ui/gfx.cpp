#include "gfx.h"
#include "interop.h"
#include <d2d1effects_2.h>
#include <dispatcherqueue.h>

namespace vt {

using namespace winrt;
namespace fx = winrt::Windows::Graphics::Effects;

Windows::UI::Color uiColor(Color c) {
    auto b = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 1.f) * 255 + .5f); };
    return { b(c.a), b(c.r), b(c.g), b(c.b) };
}

Theme& theme() { static Theme t; return t; }

static Color sys(int index) { COLORREF c = GetSysColor(index); return { GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f, 1 }; }

static DWORD regDword(const wchar_t* key, const wchar_t* name, DWORD fallback) {
    DWORD v = fallback, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &v, &n);
    return v;
}

void Theme::refresh() {
    const wchar_t* personalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    std::string mode = Settings::get()["appearance"].string("auto");
    dark = mode == "dark" || (mode != "light" && regDword(personalize, L"SystemUsesLightTheme", 0) == 0);
    std::string panels = Settings::get()["panels"].string("glass"); // "auto" follows Windows' transparency setting
    liveBackdrop = regDword(personalize, L"EnableTransparency", 1) != 0 && !Gfx::get().software; // without a graphics card Windows paints plain grey there
    reducedTransparency = panels == "solid" || (panels != "glass" && !regDword(personalize, L"EnableTransparency", 1));
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    reducedMotion = Settings::get().flag("reduceMotion", false) || (!animate && Settings::get().flag("followMotion", false));
    HIGHCONTRASTW hc{ sizeof hc };
    highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);

    windowsAccent = Settings::get()["accent"].string() == "windows";
    if (windowsAccent) try {
        using Kind = Windows::UI::ViewManagement::UIColorType;
        Windows::UI::ViewManagement::UISettings ui;
        auto get = [&](Kind k) { auto a = ui.GetColorValue(k); return Color{ a.R / 255.f, a.G / 255.f, a.B / 255.f, 1 }; };
        winAccentDark_ = get(Kind::AccentLight2);
        winAccentLight_ = get(Kind::AccentDark1);
    } catch (const hresult_error&) { windowsAccent = false; }
    colour(dark);
}

void Theme::colour(bool darkMode) {
    if (highContrast) {
        text = sys(COLOR_WINDOWTEXT);
        dim = text;
        accent = sys(COLOR_HIGHLIGHT);
        onAccent = sys(COLOR_HIGHLIGHTTEXT);
        good = warn = bad = text;
        surface = surfaceAlt = tint = fill = sys(COLOR_WINDOW);
        fillHover = fillPress = mix(surface, accent, .35f);
        stroke = focus = text;
        reducedTransparency = true;
        dark = surface.r + surface.g + surface.b < 1.5f;
        return;
    }
    dark = darkMode;
    onAccent = rgb(0xFFFFFF);
    if (dark) {
        text = rgb(0xFFFFFF, .92f); dim = rgb(0xEBEBF5, .62f); accent = rgb(0x0A78FF);
        good = rgb(0x30D158); warn = rgb(0xFF9F0A); bad = rgb(0xFF453A);
        fill = rgb(0xFFFFFF, .09f); fillHover = rgb(0xFFFFFF, .14f); fillPress = rgb(0xFFFFFF, .20f);
        stroke = rgb(0xFFFFFF, .12f); surface = rgb(0x1E1E20); surfaceAlt = rgb(0x2C2C2E); tint = rgb(0x1C1C1F); focus = rgb(0x6CB2FF);
        if (windowsAccent) { accent = winAccentDark_; onAccent = rgb(0x0B1016); }
    } else {
        text = rgb(0x1D1D1F); dim = rgb(0x3C3C43, .74f); accent = rgb(0x0069E0);
        good = rgb(0x248A3D); warn = rgb(0xB25000); bad = rgb(0xD70015);
        fill = rgb(0x000000, .055f); fillHover = rgb(0x000000, .09f); fillPress = rgb(0x000000, .14f);
        stroke = rgb(0x000000, .11f); surface = rgb(0xF2F2F5); surfaceAlt = rgb(0xFFFFFF); tint = rgb(0xF6F6F8); focus = rgb(0x0069E0, .85f);
        if (windowsAccent) accent = winAccentLight_;
    }
}

ThemeScope::ThemeScope(bool dark, bool black) : saved(theme()) {
    auto& t = theme();
    t.colour(dark);
    if (!black || t.highContrast) return;
    t.surface = t.tint = rgb(0x000000);
    t.fill = rgb(0xFFFFFF, .12f); t.fillHover = rgb(0xFFFFFF, .18f); t.fillPress = rgb(0xFFFFFF, .26f);
}

// ---- Devices ---------------------------------------------------------------------------

Gfx& Gfx::get() { static Gfx* g = new Gfx; return *g; } // never destroyed: windows may outlive statics

void Gfx::init() {
    DispatcherQueueOptions o{ sizeof o, DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
    check_hresult(CreateDispatcherQueueController(o, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(put_abi(queue_))));
    D2D1_FACTORY_OPTIONS fo{};
    check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, d2d.put_void()));
    check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory3), reinterpret_cast<IUnknown**>(dwrite.put_void())));
    auto round = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    check_hresult(d2d->CreateStrokeStyle(round, nullptr, 0, roundStroke.put()));
    compositor = wuc::Compositor();
    try { loadFont(); } catch (const hresult_error& e) { fonts = nullptr; log(L"the built-in font could not be loaded: %08X", static_cast<unsigned>(e.code())); }
    createDevice();
    if (software) theme().refresh();
    device.RenderingDeviceReplaced([this](auto&&, auto&&) { post([this] { redraw(); }); });
}

void Gfx::createDevice() {
    com_ptr<ID3D11Device> d3d;
    // The shell only uploads 2D content, so driver worker threads would cost memory for nothing.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr);
    if (FAILED(hr)) {
        software = true;
        log(L"no hardware Direct3D device (%08X); using WARP", static_cast<unsigned>(hr));
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr));
    }
    dxgi_ = d3d.as<IDXGIDevice3>();
    com_ptr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC about{};
    if (SUCCEEDED(dxgi_->GetAdapter(adapter.put())) && SUCCEEDED(adapter->GetDesc(&about)) && about.VendorId == 0x1414) software = true; // Microsoft's basic renderer
    d2dDevice_ = nullptr;
    check_hresult(d2d->CreateDevice(dxgi_.get(), d2dDevice_.put()));
    if (device) check_hresult(device.as<abi::ICompositionGraphicsDeviceInterop>()->SetRenderingDevice(d2dDevice_.get()));
    else check_hresult(compositor.as<abi::ICompositorInterop>()->CreateGraphicsDevice(d2dDevice_.get(), put_abi(device)));
}

void Gfx::handleDeviceLost() {
    log(L"graphics device lost; recreating it");
    try { createDevice(); }
    catch (const hresult_error& e) { log(L"could not recreate the graphics device: %08X", static_cast<unsigned>(e.code())); }
}

void Gfx::trim() {
    if (d2dDevice_) d2dDevice_->ClearResources(0);
    if (dxgi_) dxgi_->Trim();
}

IWICImagingFactory* Gfx::wic() {
    // Created per thread on demand: worker threads decode images too.
    thread_local com_ptr<IWICImagingFactory> f;
    if (!f) check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), f.put_void()));
    return f.get();
}

// ---- Text ------------------------------------------------------------------------------

void Gfx::loadFont() {
    HRSRC r = FindResourceW(nullptr, L"INTER", MAKEINTRESOURCEW(10)); // RCDATA
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    if (!g) return;
    auto f = dwrite.as<IDWriteFactory5>();
    com_ptr<IDWriteInMemoryFontFileLoader> loader;
    com_ptr<IDWriteFontFile> file;
    com_ptr<IDWriteFontSetBuilder1> builder;
    com_ptr<IDWriteFontSet> set;
    check_hresult(f->CreateInMemoryFontFileLoader(loader.put()));
    check_hresult(f->RegisterFontFileLoader(loader.get()));
    // The bytes stay mapped for the life of the process. Naming an owner keeps DirectWrite from copying them.
    check_hresult(loader->CreateInMemoryFontFileReference(f.get(), LockResource(g), SizeofResource(nullptr, r), d2d.get(), file.put()));
    check_hresult(f->CreateFontSetBuilder(builder.put()));
    check_hresult(builder->AddFontFile(file.get()));
    check_hresult(builder->CreateFontSet(set.put()));
    check_hresult(f->CreateFontCollectionFromFontSet(set.get(), fonts.put()));
}

IDWriteTextFormat* Gfx::textFormat(const TextStyle& s) {
    auto key = std::make_tuple(static_cast<int>(s.size * 4), s.weight, static_cast<int>(s.align), static_cast<int>(s.vertical), s.wrap ? 1 : 0);
    auto& f = formats_[key];
    if (!f) {
        // One family, tuned by size: tighter and heavier when large, open when small.
        const wchar_t* family = s.size >= 20 ? L"Segoe UI Variable Display" : s.size <= 11 ? L"Segoe UI Variable Small" : L"Segoe UI Variable Text";
        if (fonts) family = L"Inter";
        check_hresult(dwrite->CreateTextFormat(family, fonts.get(), static_cast<DWRITE_FONT_WEIGHT>(s.weight), DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                               s.size, L"", f.put()));
        f->SetTextAlignment(s.align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : s.align == Align::End ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        f->SetParagraphAlignment(s.vertical == Align::Center ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : s.vertical == Align::End ? DWRITE_PARAGRAPH_ALIGNMENT_FAR : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        f->SetWordWrapping(s.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        com_ptr<IDWriteInlineObject> dots;
        dwrite->CreateEllipsisTrimmingSign(f.get(), dots.put());
        DWRITE_TRIMMING t{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        f->SetTrimming(&t, dots.get());
    }
    return f.get();
}

com_ptr<IDWriteTextLayout> Gfx::layout(std::wstring_view text, const TextStyle& s, float w, float h) {
    com_ptr<IDWriteTextLayout> l;
    check_hresult(dwrite->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), textFormat(s), std::max(w, 0.f), std::max(h, 0.f), l.put()));
    if (s.numeric) {
        com_ptr<IDWriteTypography> t;
        dwrite->CreateTypography(t.put());
        t->AddFontFeature({ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 });
        l->SetTypography(t.get(), { 0, static_cast<UINT32>(text.size()) });
    }
    return l;
}

float Gfx::measure(std::wstring_view text, const TextStyle& s) {
    DWRITE_TEXT_METRICS m{};
    TextStyle flat = s;
    flat.align = Align::Start;
    layout(text, flat, 10000, 100)->GetMetrics(&m);
    return std::ceil(m.widthIncludingTrailingWhitespace);
}

// ---- Icons -----------------------------------------------------------------------------
// Original outlines on a 24 unit grid. M/L/C/Z as in SVG (absolute), O = circle (cx cy r),
// R = rounded rectangle (x y w h r). A leading '!' means filled.

static const std::map<std::string, const char*> kIcons = {
    { "windows", "!R3.2 3.2 8.2 8.2 .7 R12.6 3.2 8.2 8.2 .7 R3.2 12.6 8.2 8.2 .7 R12.6 12.6 8.2 8.2 .7" },
    { "logo", "!R3.2 3.2 8.2 8.2 .7 R12.6 3.2 8.2 8.2 .7 R3.2 12.6 8.2 8.2 .7 R12.6 12.6 8.2 8.2 .7" }, // the name that older widgets use
    { "switches", "R3.5 4.5 17 6.4 3.2 O7 7.7 1.2 R3.5 13.1 17 6.4 3.2 O17 16.3 1.2" },
    { "search", "O10.5 10.5 6 M15 15 L20 20" },
    { "settings", "M10.13 5.25 L10.44 2.93 L13.56 2.93 L13.87 5.25 L15.45 5.91 L17.31 4.49 L19.51 6.69 L18.09 8.55 L18.75 10.13 L21.07 10.44 L21.07 13.56 L18.75 13.87 L18.09 15.45 L19.51 17.31 L17.31 19.51 L15.45 18.09 L13.87 18.75 L13.56 21.07 L10.44 21.07 L10.13 18.75 L8.55 18.09 L6.69 19.51 L4.49 17.31 L5.91 15.45 L5.25 13.87 L2.93 13.56 L2.93 10.44 L5.25 10.13 L5.91 8.55 L4.49 6.69 L6.69 4.49 L8.55 5.91 Z O12 12 3" },
    { "close", "M6 6 L18 18 M18 6 L6 18" }, { "minimize", "M6 12 L18 12" }, { "maximize", "R6 6 12 12 2.5" },
    { "restore", "R5 8.5 10.5 10.5 2 M9 5.5 L16.5 5.5 C17.9 5.5 18.5 6.1 18.5 7.5 L18.5 15" },
    { "back", "M14.5 5.5 L8 12 L14.5 18.5" }, { "forward", "M9.5 5.5 L16 12 L9.5 18.5" },
    { "up", "M5.5 14.5 L12 8 L18.5 14.5" }, { "down", "M5.5 9.5 L12 16 L18.5 9.5" }, { "chevron", "M7 10 L12 15 L17 10" },
    { "plus", "M12 5 L12 19 M5 12 L19 12" }, { "minus", "M5 12 L19 12" }, { "check", "M5 12.5 L10 17.5 L19 7" },
    { "play", "!M8 5.2 C8 4.4 8.8 4 9.5 4.4 L19 11 C19.7 11.5 19.7 12.5 19 13 L9.5 19.6 C8.8 20 8 19.6 8 18.8 Z" },
    { "pause", "!R6.5 5 4 14 1.3 R13.5 5 4 14 1.3" },
    { "next", "!M5.5 6 C5.5 5.2 6.3 4.9 6.9 5.3 L15 11.2 C15.6 11.6 15.6 12.4 15 12.8 L6.9 18.7 C6.3 19.1 5.5 18.8 5.5 18 Z R16.5 5 2.4 14 1.1" },
    { "previous", "!M18.5 6 C18.5 5.2 17.7 4.9 17.1 5.3 L9 11.2 C8.4 11.6 8.4 12.4 9 12.8 L17.1 18.7 C17.7 19.1 18.5 18.8 18.5 18 Z R5.1 5 2.4 14 1.1" },
    { "music", "O7.5 17 2.8 O17 15 2.8 M10.3 17 L10.3 6.5 L19.8 4.5 L19.8 15" },
    { "mouse", "R6.5 3.5 11 17 5.5 M12 7 L12 10.5" },
    { "timer", "O12 13.5 7 M12 13.5 L12 9.5 M9.5 3.5 L14.5 3.5 M12 3.5 L12 6.5" },
    { "pulse", "M3 12.5 L7.5 12.5 L10 6 L14 18.5 L16.5 12.5 L21 12.5" },
    { "battery", "R3 7.5 15.5 9 2.5 M21 10.5 L21 13.5" }, { "bolt", "!M13.2 3 L5.5 13.4 L11 13.4 L10.2 21 L18.5 10.2 L12.8 10.2 Z" },
    { "wifi", "M3.5 9.5 C8.5 5 15.5 5 20.5 9.5 M6.5 13 C9.8 10.1 14.2 10.1 17.5 13 M9.6 16.4 C11 15.2 13 15.2 14.4 16.4" },
    { "ethernet", "R9.5 3.5 5 5 1.2 R3.5 15.5 5 5 1.2 R15.5 15.5 5 5 1.2 M12 8.5 L12 12 M6 15.5 L6 12 L18 12 L18 15.5" }, { "offline", "O12 12 8 M6.5 6.5 L17.5 17.5" },
    { "bluetooth", "M7 8 L17 16 L12 20 L12 4 L17 8 L7 16" },
    { "volume", "M4 9.5 L7.5 9.5 L12 5.5 L12 18.5 L7.5 14.5 L4 14.5 Z M15.5 9 C17 10.7 17 13.3 15.5 15 M18 6.5 C21 9.6 21 14.4 18 17.5" },
    { "mute", "M4 9.5 L7.5 9.5 L12 5.5 L12 18.5 L7.5 14.5 L4 14.5 Z M16 9.5 L21 14.5 M21 9.5 L16 14.5" },
    { "sun", "O12 12 3.8 M12 3 L12 5 M12 19 L12 21 M3 12 L5 12 M19 12 L21 12 M5.6 5.6 L7 7 M17 17 L18.4 18.4 M5.6 18.4 L7 17 M17 7 L18.4 5.6" },
    { "moon", "M19.5 14.5 C12 17.5 6.5 11 9.5 4.5 C1.5 8 3.5 20 12 20 C15.5 20 18.5 17.5 19.5 14.5 Z" },
    { "power", "M12 3.5 L12 11.5 M7.5 6.5 C1.5 11 4.5 20 12 20 C19.5 20 22.5 11 16.5 6.5" },
    { "lock", "R5.5 10.5 13 9.5 2.5 M8.5 10.5 L8.5 8 C8.5 3.3 15.5 3.3 15.5 8 L15.5 10.5" },
    { "signout", "M13 4.5 L7 4.5 C5.6 4.5 5 5.1 5 6.5 L5 17.5 C5 18.9 5.6 19.5 7 19.5 L13 19.5 M10 12 L20 12 M16.5 8.5 L20 12 L16.5 15.5" },
    { "restart", "M19 12 C19 20.5 6 21 5 12.5 C4.3 5 13.5 2.5 17.5 8 M17.8 4 L17.8 8.2 L13.6 8.2" },
    { "sleep", "M5 6 L11 6 L5 13 L11 13 M14 12 L19 12 L14 18 L19 18" },
    { "folder", "M3.5 7 C3.5 5.8 4.1 5.2 5.3 5.2 L9.2 5.2 L11.3 7.6 L18.7 7.6 C19.9 7.6 20.5 8.2 20.5 9.4 L20.5 17 C20.5 18.2 19.9 18.8 18.7 18.8 L5.3 18.8 C4.1 18.8 3.5 18.2 3.5 17 Z" },
    { "file", "M6 5 C6 4 6.5 3.5 7.5 3.5 L13.5 3.5 L18 8 L18 19 C18 20 17.5 20.5 16.5 20.5 L7.5 20.5 C6.5 20.5 6 20 6 19 Z M13.5 3.5 L13.5 8 L18 8" },
    { "home", "M4 11.5 L12 4.5 L20 11.5 M6.5 9.5 L6.5 19 L17.5 19 L17.5 9.5" }, { "desktop", "R3.5 5 17 11 2 M9 19.5 L15 19.5 M12 16 L12 19.5" },
    { "download", "M12 4 L12 15 M7.5 10.5 L12 15 L16.5 10.5 M5 19.5 L19 19.5" },
    { "document", "R5.5 3.5 13 17 2.2 M9 8.5 L15 8.5 M9 12 L15 12 M9 15.5 L12.5 15.5" },
    { "picture", "R3.5 5 17 14 2.5 O8.5 9.8 1.4 M5 17 L10.5 12.5 L13.5 15 L16 13 L19.5 16" }, { "video", "R3.5 6 12 12 2.5 M15.5 11 L20.5 8 L20.5 16 L15.5 13" },
    { "drive", "R3.5 8 17 8.5 2.2 M7 12.2 L12 12.2 O16.8 12.2 .6" },
    { "trash", "M4.5 7 L19.5 7 M9.5 7 L9.5 4.5 L14.5 4.5 L14.5 7 M6.5 7 L7.5 19.5 L16.5 19.5 L17.5 7 M10.5 10.5 L10.5 16 M13.5 10.5 L13.5 16" },
    { "star", "M12 4 L14.4 9.3 L20 9.9 L15.8 13.7 L17 19.3 L12 16.4 L7 19.3 L8.2 13.7 L4 9.9 L9.6 9.3 Z" },
    { "list", "M8.5 6.5 L20 6.5 M8.5 12 L20 12 M8.5 17.5 L20 17.5 O4.7 6.5 .6 O4.7 12 .6 O4.7 17.5 .6" },
    { "grid", "R4.5 4.5 6 6 1.6 R13.5 4.5 6 6 1.6 R4.5 13.5 6 6 1.6 R13.5 13.5 6 6 1.6" }, { "preview", "R3.5 5 17 14 2.5 M14.5 5 L14.5 19" },
    { "widget", "R4 4 7 7 2 R4 14 7 6 2 R14 4 6 16 2" },
    { "pin", "M9 4 L15 4 M10 4 L9.5 10.5 L6.5 14 L17.5 14 L14.5 10.5 L14 4 M12 14 L12 20.5" },
    { "unpin", "M9 4 L15 4 M10 4 L9.5 10.5 L6.5 14 L17.5 14 L14.5 10.5 L14 4 M12 14 L12 20.5 M4 4 L20 20" },
    { "hide", "M3.5 12 C8 5.5 16 5.5 20.5 12 C16 18.5 8 18.5 3.5 12 Z M5 19 L19 5" }, { "more", "!O6 12 1.5 O12 12 1.5 O18 12 1.5" },
    { "copy", "R8.5 8.5 11 11 2.2 M5.5 15.5 C4.8 15.3 4.5 14.8 4.5 14 L4.5 6.5 C4.5 5.1 5.1 4.5 6.5 4.5 L14 4.5 C14.8 4.5 15.3 4.8 15.5 5.5" },
    { "cut", "O6.5 17.5 2.6 O17.5 17.5 2.6 M8 15.4 L16.5 4 M16 15.4 L7.5 4" },
    { "paste", "R5 5.5 14 15 2.2 R9 3.5 6 4 1.2" }, { "rename", "M4 20 L8.5 19 L19 8.5 L15.5 5 L5 15.5 Z M13 7.5 L16.5 11" },
    { "calendar", "R4 5.5 16 14.5 2.5 M4 10 L20 10 M8.5 3.5 L8.5 7 M15.5 3.5 L15.5 7" },
    { "cpu", "R6.5 6.5 11 11 2 R10 10 4 4 .8 M9.5 3.5 L9.5 6.5 M14.5 3.5 L14.5 6.5 M9.5 17.5 L9.5 20.5 M14.5 17.5 L14.5 20.5 M3.5 9.5 L6.5 9.5 M3.5 14.5 L6.5 14.5 M17.5 9.5 L20.5 9.5 M17.5 14.5 L20.5 14.5" },
    { "memory", "R3.5 7 17 9 1.8 M7.5 10 L7.5 13 M12 10 L12 13 M16.5 10 L16.5 13 M6.5 16 L6.5 18.5 M12 16 L12 18.5 M17.5 16 L17.5 18.5" },
    { "window", "R3.5 5 17 14 2.5 M3.5 9 L20.5 9" }, { "tray", "M5 15 L12 8 L19 15" },
    { "bell", "M6 16.5 C7.5 14.5 7 12 7 10.5 C7 3.5 17 3.5 17 10.5 C17 12 16.5 14.5 18 16.5 Z M10.5 19.5 C11.2 20.3 12.8 20.3 13.5 19.5" },
    { "info", "O12 12 8 M12 11 L12 16 M12 8 L12 8.1" }, { "dice", "R4.5 4.5 15 15 3.5 O9 9 .9 O15 15 .9 O15 9 .9 O9 15 .9" },
};

bool Gfx::iconFilled(const std::string& name) { auto it = icons_.find(name); return it != icons_.end() && it->second.second; }

ID2D1PathGeometry* Gfx::icon(const std::string& name) {
    auto found = icons_.find(name);
    if (found != icons_.end()) return found->second.first.get();
    auto src = kIcons.find(name);
    if (src == kIcons.end()) return nullptr;
    const char* p = src->second;
    bool filled = *p == '!';
    if (filled) ++p;
    com_ptr<ID2D1PathGeometry> g;
    check_hresult(d2d->CreatePathGeometry(g.put()));
    com_ptr<ID2D1GeometrySink> s;
    check_hresult(g->Open(s.put()));
    s->SetFillMode(D2D1_FILL_MODE_WINDING);
    bool open = false;
    auto num = [&] { char* e; float v = std::strtof(p, &e); p = e; return v; };
    auto pt = [&] { float x = num(), y = num(); return D2D1::Point2F(x, y); };
    auto end = [&](D2D1_FIGURE_END how) { if (open) s->EndFigure(how); open = false; };
    while (*p) {
        char c = *p++;
        if (c == ' ') continue;
        if (c == 'M') { end(D2D1_FIGURE_END_OPEN); s->BeginFigure(pt(), D2D1_FIGURE_BEGIN_FILLED); open = true; }
        else if (c == 'L') s->AddLine(pt());
        else if (c == 'C') { auto a = pt(), b = pt(), d = pt(); s->AddBezier({ a, b, d }); }
        else if (c == 'Z') end(D2D1_FIGURE_END_CLOSED);
        else if (c == 'O') {
            end(D2D1_FIGURE_END_OPEN);
            float x = num(), y = num(), r = num();
            s->BeginFigure({ x - r, y }, D2D1_FIGURE_BEGIN_FILLED);
            s->AddArc({ { x + r, y }, { r, r }, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
            s->AddArc({ { x - r, y }, { r, r }, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
        } else if (c == 'R') {
            end(D2D1_FIGURE_END_OPEN);
            float x = num(), y = num(), w = num(), h = num(), r = num();
            auto arc = [&](float ax, float ay) { s->AddArc({ { ax, ay }, { r, r }, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL }); };
            s->BeginFigure({ x + r, y }, D2D1_FIGURE_BEGIN_FILLED);
            s->AddLine({ x + w - r, y }); arc(x + w, y + r);
            s->AddLine({ x + w, y + h - r }); arc(x + w - r, y + h);
            s->AddLine({ x + r, y + h }); arc(x, y + h - r);
            s->AddLine({ x, y + r }); arc(x + r, y);
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
        } else break;
    }
    end(D2D1_FIGURE_END_OPEN);
    check_hresult(s->Close());
    icons_[name] = { g, filled };
    return g.get();
}

ID2D1PathGeometry* Gfx::squircle() {
    if (squircle_) return squircle_.get();
    com_ptr<ID2D1GeometrySink> s;
    check_hresult(d2d->CreatePathGeometry(squircle_.put()));
    check_hresult(squircle_->Open(s.put()));
    for (int i = 0; i < 128; ++i) { // a superellipse: its curvature has no sudden start, unlike a rounded rectangle
        float a = i * 6.2831853f / 128, c = std::cos(a), n = std::sin(a);
        D2D1_POINT_2F p{ 12 + 12 * std::copysign(std::pow(std::fabs(c), .4f), c), 12 + 12 * std::copysign(std::pow(std::fabs(n), .4f), n) };
        if (i) s->AddLine(p); else s->BeginFigure(p, D2D1_FIGURE_BEGIN_FILLED);
    }
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    check_hresult(s->Close());
    return squircle_.get();
}

// ---- Canvas ----------------------------------------------------------------------------

ID2D1SolidColorBrush* Canvas::brush(Color c) {
    if (!brush_) check_hresult(dc->CreateSolidColorBrush(c, brush_.put()));
    else brush_->SetColor(c);
    return brush_.get();
}
void Canvas::fill(const RectF& r, Color c) { dc->FillRectangle(r.d2d(), brush(c)); }
void Canvas::fillRound(const RectF& r, float radius, Color c) { dc->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), radius, radius), brush(c)); }
void Canvas::strokeRound(const RectF& r, float radius, Color c, float width) {
    RectF i = r.inset(width / 2);
    dc->DrawRoundedRectangle(D2D1::RoundedRect(i.d2d(), radius - width / 2, radius - width / 2), brush(c), width);
}
void Canvas::circle(float x, float y, float radius, Color c) { dc->FillEllipse(D2D1::Ellipse({ x, y }, radius, radius), brush(c)); }
void Canvas::line(float x0, float y0, float x1, float y1, Color c, float width) { dc->DrawLine({ x0, y0 }, { x1, y1 }, brush(c), width, Gfx::get().roundStroke.get()); }

void Canvas::arc(float cx, float cy, float radius, float from, float to, Color c, float width) {
    to = std::min(to, from + .9999f);
    if (to <= from) return;
    auto at = [&](float turn) { float a = turn * 6.2831853f - 1.5707963f; return D2D1::Point2F(cx + radius * std::cos(a), cy + radius * std::sin(a)); };
    com_ptr<ID2D1PathGeometry> g;
    check_hresult(Gfx::get().d2d->CreatePathGeometry(g.put()));
    com_ptr<ID2D1GeometrySink> s;
    check_hresult(g->Open(s.put()));
    s->BeginFigure(at(from), D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddArc({ at(to), { radius, radius }, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, to - from > .5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL });
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    dc->DrawGeometry(g.get(), brush(c), width, Gfx::get().roundStroke.get());
}

void Canvas::polyline(const std::vector<D2D1_POINT_2F>& pts, Color c, float width, const RectF* fillTo) {
    if (pts.size() < 2) return;
    auto make = [&](bool closed) {
        com_ptr<ID2D1PathGeometry> g;
        check_hresult(Gfx::get().d2d->CreatePathGeometry(g.put()));
        com_ptr<ID2D1GeometrySink> s;
        check_hresult(g->Open(s.put()));
        s->BeginFigure(closed ? D2D1::Point2F(pts.front().x, fillTo->b) : pts.front(), closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLines(pts.data(), static_cast<UINT32>(pts.size()));
        if (closed) s->AddLine({ pts.back().x, fillTo->b });
        s->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        s->Close();
        return g;
    };
    if (fillTo) dc->FillGeometry(make(true).get(), brush(alpha(c, .18f)));
    dc->DrawGeometry(make(false).get(), brush(c), width, Gfx::get().roundStroke.get());
}

void Canvas::text(std::wstring_view s, const RectF& r, Color c, const TextStyle& st) {
    if (s.empty() || r.w() <= 0) return;
    auto l = Gfx::get().layout(s, st, r.w(), r.h());
    dc->DrawTextLayout({ r.l, r.t }, l.get(), brush(c), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Canvas::icon(const std::string& name, const RectF& r, Color c, float weight) {
    auto& g = Gfx::get();
    auto* geo = g.icon(name);
    if (!geo) return;
    float s = std::min(r.w(), r.h()) / 24;
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(r.cx() - 12 * s, r.cy() - 12 * s) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
    if (g.iconFilled(name)) dc->FillGeometry(geo, brush(c));
    else dc->DrawGeometry(geo, brush(c), weight, g.roundStroke.get());
    dc->SetTransform(old);
}

void Canvas::image(const Pixels& p, const RectF& r, float opacity, float radius, bool cover) {
    if (!p || p->w <= 0 || p->h <= 0) return;
    com_ptr<ID2D1Bitmap1> b;
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(p->w, p->h), p->px.data(), p->w * 4, &props, b.put()))) return;
    float s = cover ? std::max(r.w() / p->w, r.h() / p->h) : std::min(r.w() / p->w, r.h() / p->h);
    RectF d = RectF::xywh(r.cx() - p->w * s / 2, r.cy() - p->h * s / 2, p->w * s, p->h * s);
    if (radius > 0 || cover) {
        com_ptr<ID2D1BitmapBrush1> bb;
        auto bp = D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        auto op = D2D1::BrushProperties(opacity, D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(d.l, d.t));
        if (FAILED(dc->CreateBitmapBrush(b.get(), &bp, &op, bb.put()))) return;
        RectF a = cover ? r : d;
        dc->FillRoundedRectangle(D2D1::RoundedRect(a.d2d(), radius, radius), bb.get());
    } else {
        auto dr = d.d2d();
        dc->DrawBitmap(b.get(), &dr, opacity, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
}

static com_ptr<ID2D1LinearGradientBrush> vertical(ID2D1DeviceContext* dc, float t, float b, Color top, Color bottom) {
    D2D1_GRADIENT_STOP stops[] = { { 0, top }, { 1, bottom } };
    com_ptr<ID2D1GradientStopCollection> c;
    com_ptr<ID2D1LinearGradientBrush> g;
    check_hresult(dc->CreateGradientStopCollection(stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, c.put()));
    check_hresult(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, t }, { 0, b }), c.get(), g.put()));
    return g;
}

void Canvas::gradientRound(const RectF& r, float radius, Color top, Color bottom) { dc->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), radius, radius), vertical(dc, r.t, r.b, top, bottom).get()); }

struct InSquircle { // draws in squircle units: 24 across
    ID2D1DeviceContext* dc;
    D2D1_MATRIX_3X2_F old;
    InSquircle(ID2D1DeviceContext* d, const RectF& r) : dc(d) {
        dc->GetTransform(&old);
        dc->SetTransform(D2D1::Matrix3x2F::Scale(r.w() / 24, r.h() / 24) * D2D1::Matrix3x2F::Translation(r.l, r.t) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
    }
    ~InSquircle() { dc->SetTransform(old); }
};

void Canvas::squircle(const RectF& r, Color top, Color bottom) {
    InSquircle in(dc, r);
    dc->FillGeometry(Gfx::get().squircle(), vertical(dc, 0, 24, top, bottom).get());
}

void Canvas::windowsMark(const RectF& r, std::optional<Color> flat) {
    float gap = r.w() * .07f, s = (r.w() - gap) / 2;
    auto blue = vertical(dc, r.t, r.b, rgb(0x35B8FF), rgb(0x0067D6));
    for (int i = 0; i < 4; ++i) {
        RectF p = RectF::xywh(r.l + (i % 2) * (s + gap), r.t + (i / 2) * (s + gap), s, s);
        dc->FillRoundedRectangle(D2D1::RoundedRect(p.d2d(), s * .09f, s * .09f), flat ? static_cast<ID2D1Brush*>(brush(*flat)) : blue.get());
    }
}

void Canvas::appIcon(const Pixels& p, const RectF& area) {
    if (!p || p->w <= 0 || p->h <= 0) return;
    if (!Settings::get().flag("plates", true)) { image(p, area); return; }
    // How the picture fills its square decides how it meets the plate.
    int l = p->w, t = p->h, r = -1, b = -1;
    double solid = 0, sum[3]{}, edge[3]{}, edges = 0;
    auto at = [&](int x, int y) { return p->px[static_cast<size_t>(y) * p->w + x]; };
    for (int y = 0; y < p->h; ++y) for (int x = 0; x < p->w; ++x) {
        uint32_t c = at(x, y);
        if (c >> 24 < 128) continue;
        l = std::min(l, x); r = std::max(r, x); t = std::min(t, y); b = std::max(b, y);
        ++solid;
        for (int k = 0; k < 3; ++k) sum[k] += (c >> (16 - 8 * k) & 255) / 255.0;
    }
    if (r < l) { image(p, area); return; }
    float w = static_cast<float>(r - l + 1), h = static_cast<float>(b - t + 1);
    bool full = solid / (w * h) > .9 && std::fabs(w - h) < .06f * w && w > p->w * .6f;
    if (full) for (int i = 0; i < static_cast<int>(w); ++i) for (int y : { t + 1, b - 1 }) { // the colour along the rim fills what the outline leaves open
        uint32_t c = at(l + i, std::clamp(y, 0, p->h - 1));
        if (c >> 24 < 250) continue;
        for (int k = 0; k < 3; ++k) edge[k] += (c >> (16 - 8 * k) & 255) / 255.0;
        ++edges;
    }
    double red = sum[0] / solid, green = sum[1] / solid, blue = sum[2] / solid;
    bool pale = .2126 * red + .7152 * green + .0722 * blue > .84 && std::max({ red, green, blue }) - std::min({ red, green, blue }) < .12;
    RectF plate = area.inset(area.w() * .035f);
    for (int i = 3; i > 0; --i) squircle(plate.inset(-.4f * i).offset(0, .5f * i), rgb(0x000000, .05f), rgb(0x000000, .09f));
    Color top = pale ? rgb(0x4A4A4E) : rgb(0xFFFFFF), bottom = pale ? rgb(0x1F1F22) : rgb(0xE6E6EA);
    if (full && edges) top = bottom = { static_cast<float>(edge[0] / edges), static_cast<float>(edge[1] / edges), static_cast<float>(edge[2] / edges), 1 };
    squircle(plate, top, bottom);
    float s = full ? plate.w() * 1.01f / std::min(w, h) : plate.w() * (solid / (w * h) > .72 ? .66f : .72f) / std::max(w, h);
    RectF d = RectF::xywh(plate.cx() - (l + w / 2) * s, plate.cy() - (t + h / 2) * s, p->w * s, p->h * s);
    if (!full) { image(p, d); return; }
    D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Scale(plate.w() / 24, plate.h() / 24) * D2D1::Matrix3x2F::Translation(plate.l, plate.t);
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), Gfx::get().squircle(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, m), nullptr);
    image(p, d);
    dc->PopLayer();
}

float brightness(const Pixels& p) {
    if (!p || p->px.empty()) return -1;
    double sum = 0;
    size_t n = 0;
    for (size_t i = 0; i < p->px.size(); i += 37, ++n) { uint32_t c = p->px[i]; sum += (.2126 * (c >> 16 & 255) + .7152 * (c >> 8 & 255) + .0722 * (c & 255)) / 255; }
    return static_cast<float>(sum / static_cast<double>(n));
}

Color vividColour(const Pixels& p) {
    if (!p || p->px.empty()) return rgb(0xFFFFFF);
    double sum[3] = {}, all = 0;
    for (size_t i = 0; i < p->px.size(); i += 7) { // colourful, bright pixels count most
        uint32_t c = p->px[i];
        double v[3] = { (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0 };
        double most = std::max({ v[0], v[1], v[2] }), least = std::min({ v[0], v[1], v[2] }), weight = (most - least) * (most - least) * most;
        for (int k = 0; k < 3; ++k) sum[k] += v[k] * weight;
        all += weight;
    }
    if (all < p->px.size() / 7 * .004) return rgb(0xF2F2F7); // a black and white cover
    float out[3], most = 0;
    for (int k = 0; k < 3; ++k) { out[k] = static_cast<float>(sum[k] / all); most = std::max(most, out[k]); }
    for (float& v : out) { v /= most; v = v + (1 - v) * .12f; } // full brightness, to glow on black
    return { out[0], out[1], out[2], 1 };
}

// ---- Surface ---------------------------------------------------------------------------

void Surface::create() {
    auto& c = Gfx::get().compositor;
    visual = c.CreateSpriteVisual();
    brush = c.CreateSurfaceBrush();
    brush.Stretch(wuc::CompositionStretch::None);
    brush.HorizontalAlignmentRatio(0);
    brush.VerticalAlignmentRatio(0);
    visual.Brush(brush);
}

void Surface::resize(int w, int h) {
    w_ = std::max(w, 1);
    h_ = std::max(h, 1);
    visual.Size({ static_cast<float>(w_), static_cast<float>(h_) });
}

void Surface::draw(float scale, const std::function<void(Canvas&)>& paint) {
    if (w_ <= 0) return;
    auto& g = Gfx::get();
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!surface_) {
            surface_ = g.device.CreateDrawingSurface({ static_cast<float>(w_), static_cast<float>(h_) }, Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                                                     Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
            brush.Surface(surface_);
            allocW_ = w_; allocH_ = h_;
        } else if (allocW_ != w_ || allocH_ != h_) {
            surface_.as<abi::ICompositionDrawingSurfaceInterop>()->Resize({ w_, h_ });
            allocW_ = w_; allocH_ = h_;
        }
        auto interop = surface_.as<abi::ICompositionDrawingSurfaceInterop>();
        Canvas c;
        com_ptr<ID2D1DeviceContext> dc;
        POINT at{};
        HRESULT hr = interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext), dc.put_void(), &at);
        if (SUCCEEDED(hr)) {
            c.dc = dc.get();
            c.scale = scale;
            dc->SetDpi(96, 96);
            dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            dc->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(static_cast<float>(at.x), static_cast<float>(at.y)));
            try { paint(c); }
            catch (...) { interop->EndDraw(); throw; }
            hr = interop->EndDraw();
        }
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == D2DERR_RECREATE_TARGET) { g.handleDeviceLost(); continue; }
        if (FAILED(hr)) log(L"paint failed: %08X", static_cast<unsigned>(hr));
        return;
    }
}

void Surface::release() {
    if (brush) brush.Surface(nullptr);
    surface_ = nullptr;
}

// ---- Images ----------------------------------------------------------------------------

Pixels pixelsFromBitmap(HBITMAP bmp) {
    BITMAP b{};
    if (!bmp || !GetObjectW(bmp, sizeof b, &b) || b.bmWidth <= 0 || b.bmHeight == 0) return {};
    auto im = std::make_shared<lens::Image>();
    im->w = b.bmWidth;
    im->h = std::abs(b.bmHeight);
    im->px.resize(static_cast<size_t>(im->w) * im->h);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), im->w, -im->h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    HDC dc = GetDC(nullptr);
    int ok = GetDIBits(dc, bmp, 0, im->h, im->px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (!ok) return {};
    bool any = std::any_of(im->px.begin(), im->px.end(), [](uint32_t p) { return p >> 24; });
    if (!any) for (auto& p : im->px) p |= 0xFF000000u;
    return im;
}

static Pixels fromSource(IWICBitmapSource* src) {
    com_ptr<IWICFormatConverter> conv;
    auto* f = Gfx::get().wic();
    if (FAILED(f->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return {};
    UINT w, h;
    if (FAILED(conv->GetSize(&w, &h)) || !w || !h || w > 16384 || h > 16384) return {};
    auto im = std::make_shared<lens::Image>();
    im->w = w;
    im->h = h;
    im->px.resize(static_cast<size_t>(w) * h);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(im->px.size() * 4), reinterpret_cast<BYTE*>(im->px.data())))) return {};
    return im;
}

static Pixels decode(IWICBitmapDecoder* d, int maxSize) {
    com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(d->GetFrame(0, frame.put()))) return {};
    UINT w, h;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h) return {};
    if (static_cast<int>(std::max(w, h)) <= maxSize) return fromSource(frame.get());
    double s = static_cast<double>(maxSize) / std::max(w, h);
    com_ptr<IWICBitmapScaler> sc;
    if (FAILED(Gfx::get().wic()->CreateBitmapScaler(sc.put())) ||
        FAILED(sc->Initialize(frame.get(), std::max(1u, static_cast<UINT>(w * s)), std::max(1u, static_cast<UINT>(h * s)), WICBitmapInterpolationModeFant))) return {};
    return fromSource(sc.get());
}

Pixels pixelsFromIcon(HICON icon, int size) {
    com_ptr<IWICBitmap> b;
    if (!icon || FAILED(Gfx::get().wic()->CreateBitmapFromHICON(icon, b.put()))) return {};
    (void)size;
    return fromSource(b.get());
}

Pixels pixelsFromMemory(std::string_view bytes, int maxSize) {
    com_ptr<IWICStream> s;
    com_ptr<IWICBitmapDecoder> d;
    auto* f = Gfx::get().wic();
    if (FAILED(f->CreateStream(s.put())) || FAILED(s->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data())), static_cast<DWORD>(bytes.size()))) ||
        FAILED(f->CreateDecoderFromStream(s.get(), nullptr, WICDecodeMetadataCacheOnDemand, d.put()))) return {};
    return decode(d.get(), maxSize);
}

Pixels pixelsFromStream(IStream* s, int maxSize) {
    com_ptr<IWICBitmapDecoder> d;
    if (!s || FAILED(Gfx::get().wic()->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnDemand, d.put()))) return {};
    return decode(d.get(), maxSize);
}

Pixels shellImage(IShellItem* item, int size, SIIGBF flags) {
    com_ptr<IShellItemImageFactory> f;
    HBITMAP b = nullptr;
    if (!item || FAILED(item->QueryInterface(f.put())) || FAILED(f->GetImage({ size, size }, flags, &b))) return {};
    auto p = pixelsFromBitmap(b);
    DeleteObject(b);
    return p;
}

// ---- Wallpaper -------------------------------------------------------------------------

Pixels wallpaperRegion(const RECT& area) {
    auto out = std::make_shared<lens::Image>();
    out->w = area.right - area.left;
    out->h = area.bottom - area.top;
    if (out->w <= 0 || out->h <= 0) return {};
    COLORREF bg = GetSysColor(COLOR_DESKTOP);
    std::wstring path;
    DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
    HMONITOR mon = MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(mon, &mi);
    RECT m = mi.rcMonitor;
    com_ptr<IDesktopWallpaper> dw;
    if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), dw.put_void()))) {
        dw->GetBackgroundColor(&bg);
        dw->GetPosition(&pos);
        UINT n = 0;
        dw->GetMonitorDevicePathCount(&n);
        for (UINT i = 0; i < n; ++i) {
            PWSTR id = nullptr, wp = nullptr;
            RECT r{};
            if (SUCCEEDED(dw->GetMonitorDevicePathAt(i, &id)) && SUCCEEDED(dw->GetMonitorRECT(id, &r)) && EqualRect(&r, &m) && SUCCEEDED(dw->GetWallpaper(id, &wp)) && wp) path = wp;
            CoTaskMemFree(id);
            CoTaskMemFree(wp);
        }
    }
    if (path.empty()) {
        wchar_t p[MAX_PATH] = {};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, p, 0)) path = p;
    }
    uint32_t back = 0xFF000000u | GetRValue(bg) << 16 | GetGValue(bg) << 8 | GetBValue(bg);
    out->px.assign(static_cast<size_t>(out->w) * out->h, back);
    com_ptr<IWICBitmapDecoder> dec;
    com_ptr<IWICBitmapFrameDecode> frame;
    auto* f = Gfx::get().wic();
    UINT iw = 0, ih = 0;
    if (path.empty() || FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put())) ||
        FAILED(dec->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&iw, &ih)) || !iw || !ih) return out;
    if (pos == DWPOS_SPAN) {
        int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        m = { x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
    }
    double mw = m.right - m.left, mh = m.bottom - m.top, w = iw, h = ih;
    if (pos == DWPOS_STRETCH) { w = mw; h = mh; }
    else if (pos == DWPOS_FILL || pos == DWPOS_SPAN) { double s = std::max(mw / iw, mh / ih); w = iw * s; h = ih * s; }
    else if (pos == DWPOS_FIT) { double s = std::min(mw / iw, mh / ih); w = iw * s; h = ih * s; }
    int dw_ = std::max(1, static_cast<int>(w + .5)), dh_ = std::max(1, static_cast<int>(h + .5));
    int x0 = m.left + static_cast<int>((mw - dw_) / 2), y0 = m.top + static_cast<int>((mh - dh_) / 2);
    if (pos == DWPOS_TILE) { x0 = m.left; y0 = m.top; }
    com_ptr<IWICBitmapScaler> sc;
    com_ptr<IWICFormatConverter> conv;
    if (FAILED(f->CreateBitmapScaler(sc.put())) || FAILED(sc->Initialize(frame.get(), dw_, dh_, WICBitmapInterpolationModeLinear)) || FAILED(f->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(sc.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return out;
    auto blit = [&](int ox, int oy) {
        RECT img{ ox, oy, ox + dw_, oy + dh_ }, r;
        if (!IntersectRect(&r, &img, &area)) return;
        WICRect src{ r.left - ox, r.top - oy, r.right - r.left, r.bottom - r.top };
        size_t at = static_cast<size_t>(r.top - area.top) * out->w + (r.left - area.left);
        conv->CopyPixels(&src, out->w * 4, static_cast<UINT>((out->px.size() - at) * 4), reinterpret_cast<BYTE*>(out->px.data() + at));
    };
    if (pos == DWPOS_TILE) { for (int y = y0; y < area.bottom; y += dh_) for (int x = x0; x < area.right; x += dw_) blit(x, y); }
    else blit(x0, y0);
    return out;
}

std::wstring wallpaperKey(bool& slideshow) {
    std::wstring key;
    slideshow = false;
    com_ptr<IDesktopWallpaper> dw;
    if (FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), dw.put_void()))) return key;
    DESKTOP_SLIDESHOW_STATE st{};
    if (SUCCEEDED(dw->GetStatus(&st))) slideshow = (st & DSS_SLIDESHOW) != 0;
    COLORREF bg = 0;
    DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
    dw->GetBackgroundColor(&bg);
    dw->GetPosition(&pos);
    key = format(L"%d %06X", static_cast<int>(pos), static_cast<unsigned>(bg));
    UINT n = 0;
    dw->GetMonitorDevicePathCount(&n);
    for (UINT i = 0; i < n; ++i) {
        PWSTR id = nullptr, wp = nullptr;
        if (SUCCEEDED(dw->GetMonitorDevicePathAt(i, &id)) && SUCCEEDED(dw->GetWallpaper(id, &wp)) && wp) key += std::wstring(L"|") + wp;
        CoTaskMemFree(id);
        CoTaskMemFree(wp);
    }
    return key;
}

// ---- Effects ---------------------------------------------------------------------------

struct Effect : implements<Effect, fx::IGraphicsEffect, fx::IGraphicsEffectSource, abi::IGraphicsEffectD2D1Interop> {
    GUID id;
    std::vector<Windows::Foundation::IPropertyValue> props;
    std::vector<fx::IGraphicsEffectSource> sources;
    hstring name;
    explicit Effect(GUID g) : id(g) {}
    hstring Name() { return name; }
    void Name(const hstring& n) { name = n; }
    HRESULT STDMETHODCALLTYPE GetEffectId(GUID* g) noexcept override { *g = id; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR, UINT*, abi::PropertyMapping*) noexcept override { return E_INVALIDARG; }
    HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* n) noexcept override { *n = static_cast<UINT>(props.size()); return S_OK; }
    HRESULT STDMETHODCALLTYPE GetProperty(UINT i, void** v) noexcept override { if (i >= props.size()) return E_BOUNDS; copy_to_abi(props[i], *v); return S_OK; }
    HRESULT STDMETHODCALLTYPE GetSource(UINT i, void** v) noexcept override { if (i >= sources.size()) return E_BOUNDS; copy_to_abi(sources[i], *v); return S_OK; }
    HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* n) noexcept override { *n = static_cast<UINT>(sources.size()); return S_OK; }
};

wuc::CompositionEffectBrush frostBrush(float blur, float saturation) {
    auto value = [](auto v) { return Windows::Foundation::PropertyValue::CreateSingle(v).template as<Windows::Foundation::IPropertyValue>(); };
    auto number = [](uint32_t v) { return Windows::Foundation::PropertyValue::CreateUInt32(v).as<Windows::Foundation::IPropertyValue>(); };
    fx::IGraphicsEffectSource src = wuc::CompositionEffectSourceParameter(L"backdrop");
    if (blur > 0) {
        auto b = make_self<Effect>(CLSID_D2D1GaussianBlur);
        b->props = { value(blur), number(1 /* balanced */), number(D2D1_BORDER_MODE_HARD) };
        b->sources = { src };
        src = b.as<fx::IGraphicsEffectSource>();
    }
    auto s = make_self<Effect>(CLSID_D2D1Saturation);
    s->props = { value(saturation) };
    s->sources = { src };
    auto& c = Gfx::get().compositor;
    auto brush = c.CreateEffectFactory(s.as<fx::IGraphicsEffect>()).CreateBrush();
    brush.SetSourceParameter(L"backdrop", c.CreateHostBackdropBrush());
    return brush;
}

} // namespace vt
