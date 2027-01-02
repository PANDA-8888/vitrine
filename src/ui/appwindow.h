// What every app window shares: a frosted frame with its own title area, the Windows 11 snap
// layouts, a remembered size, smooth scrolling, groups of rows, and one process per app.
#pragma once
#include "window.h"

namespace vt {

// A scrolled area. The wheel moves it smoothly.
struct Scroller {
    float pos = 0, to = 0, view = 0, extent = 0;
    Glide glide;
    float limit() const { return std::max(0.f, extent - view); }
    void set(float p) { pos = to = std::clamp(p, 0.f, limit()); glide = {}; }
    void wheel(Window& w, float dips) { to = std::clamp(to - dips, 0.f, limit()); w.invalidate(); }
    void reveal(float top, float bottom) { set(std::clamp(to, std::min(bottom - view, top), top)); }
    void step(Window& w);                                            // once in every paint
    void bar(Ui& ui, const RectF& area, const std::string& id);      // along the right edge of `area`
};

// White or grey sheets that hold rows with a line between them, as in every settings page.
struct Rows {
    Ui& ui;
    RectF& p;                                                        // moves down as things are added
    RectF left{};
    bool first = true;
    static void sheet(Ui& ui, const RectF& r, float radius = 10);
    void group(float height) { left = p.takeTop(height, 18); first = true; sheet(ui, left); }
    RectF row(float height);
    void header(const std::wstring& s) { ui.label(s, p.takeTop(20, 7).inset(4, 0), { 13, 650 }); }
    void note(const std::wstring& s, float height) { p.t -= 8; ui.label(s, p.takeTop(height, 12).inset(4, 0), { .size = 12, .wrap = true, .vertical = Align::Start }, theme().dim); }
    void value(const std::wstring& name, const std::wstring& v, float height = 38);
    void toggle(const std::string& id, const std::wstring& title, const std::wstring& detail, bool on, std::function<void()> click);
    void slider(const std::string& id, const std::wstring& title, float v, float lo, float hi, const std::wstring& shown, std::function<void(float)> change, std::function<void(float)> done = {});
    void choice(const std::string& id, const std::wstring& title, const std::string& current, const std::vector<std::pair<std::string, std::wstring>>& options, std::function<void(const std::string&)> set);
    // A button at the right that shows the current choice and opens a menu with all of them.
    void pick(const std::string& id, const std::wstring& title, const std::wstring& current, std::function<std::vector<MenuItem>()> items);
    void action(const std::string& id, const std::wstring& title, const std::wstring& detail, const std::wstring& button, std::function<void()> click);
    void link(const std::string& id, const std::string& icon, const std::wstring& title, std::function<void()> click); // the whole row opens something
};

class AppWindow : public Window {
public:
    float titleHeight = 48;                                          // drags the window where there is no control
    // `name` is the key under which the size is remembered. `args` is the rest of the command line.
    void openFrame(const std::wstring& title, const std::wstring& name, float w, float h, float minW, float minH);
    virtual void arguments(const std::wstring& line, bool running) = 0;
    virtual bool mayClose() { return true; }
    void appear();                                                   // for the first time
    void front();
    void onSize() override;
    void onThemeChanged() override;
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override { return frame(m, w, l); }
protected:
    std::optional<LRESULT> frame(UINT m, WPARAM w, LPARAM l);
    // The white page next to a sidebar of glass.
    void page(Ui& ui, const RectF& r);
    bool sideItem(Ui& ui, RectF& nav, const std::string& id, const std::string& icon, const std::wstring& title, uint32_t colour, bool on, std::function<void()> click);
    void clipControls(size_t from, const RectF& r);                  // controls outside a scrolled area must not be hit
    std::wstring name_;
    float minW_ = 300, minH_ = 200;
    bool full_ = false;
};

std::vector<std::wstring> splitArguments(const std::wstring& line);
bool ask(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& yes, bool danger = true);
std::wstring pickFile(HWND owner, bool save, const std::vector<std::pair<std::wstring, std::wstring>>& types, const std::wstring& name = {}, const std::wstring& folder = {}, const wchar_t* extension = nullptr);
void openUri(const std::wstring& target, const std::wstring& args = {});

// Runs an app with one window. A second start hands its arguments to the first.
int runApp(const wchar_t* id, const wchar_t* title, const wchar_t* line, const std::function<std::unique_ptr<AppWindow>()>& make);

} // namespace vt
