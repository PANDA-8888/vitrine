// A composition-backed window with immediate-mode controls. Controls register themselves while
// painting, and that one list drives mouse, keyboard, focus and UI Automation.
#pragma once
#include "glass.h"

namespace vt {

enum class Role { Button, MenuItem, Toggle, Slider, Text, Edit, ListItem, Tab, Group };

struct Control {
    std::string id;
    RectF r;
    Role role = Role::Button;
    std::wstring name;            // what a screen reader says
    std::wstring value;
    bool focusable = true, enabled = true, on = false, selected = false;
    float number = 0, min = 0, max = 1, step = .05f;
    std::function<void()> click;
    std::function<void()> doubleClick;
    std::function<void(POINT)> context;              // screen position
    std::function<void(float)> change;               // sliders
    std::function<void(float)> done;                 // sliders that take their value when they are let go
    std::function<void(float x, float y, int phase)> drag; // 0 start, 1 move, 2 drop, 3 cancel
    std::wstring tip;
    bool quickTip = false;                            // shows its tip at once
};

struct EditState {
    std::wstring text;
    int caret = 0, anchor = 0;
    float scroll = 0;
    void set(std::wstring s) { text = std::move(s); caret = anchor = static_cast<int>(text.size()); }
    void selectAll() { anchor = 0; caret = static_cast<int>(text.size()); }
};

class Window;

struct ButtonStyle { float radius = 7; bool filled = false, quiet = true, primary = false; Align align = Align::Center; float iconSize = 18, text = 13; };

// Passed to paint(). Draws and registers controls.
class Ui : public Canvas {
public:
    Ui(Canvas& c, Window& w) : Canvas(c), win(w) {}
    Window& win;
    bool hot(const std::string& id) const;
    bool pressed(const std::string& id) const;
    std::optional<float> held(const std::string& id) const; // where the pointer holds a slider right now
    bool focused(const std::string& id) const;
    Control& add(Control c);
    void label(std::wstring_view s, const RectF& r, const TextStyle& st = {}, std::optional<Color> c = {});

    Control& button(const std::string& id, const RectF& r, const std::string& icon, const std::wstring& text, std::function<void()> click, const ButtonStyle& s = {});
    Control& toggle(const std::string& id, const RectF& r, const std::wstring& name, bool on, std::function<void()> click);
    Control& slider(const std::string& id, const RectF& r, const std::wstring& name, float v, float lo, float hi, std::function<void(float)> change, std::function<void(float)> done = {});
    Control& edit(const std::string& id, const RectF& r, const std::wstring& name, EditState& state, const std::wstring& hint, std::function<void()> changed, const std::string& icon = {});
    void progress(const RectF& r, float v, Color c);
    void divider(const RectF& r);
    // A value that moves to `to` like a spring and repaints until it is there.
    float ease(const std::string& id, float to, float periodMs = 260);
    // One choice of a few, side by side, with a thumb that slides to the chosen one.
    void segments(const std::string& id, const RectF& r, const std::vector<std::pair<std::string, std::wstring>>& options, const std::string& current, std::function<void(const std::string&)> set);
    // The round close, minimize and zoom buttons at the top left of a window.
    void windowButtons(float x, float y, bool canMinimize, bool canZoom, const char* closeId = "closewindow");
    void focusRing(const RectF& r, float radius);
};

struct WindowOptions {
    std::wstring title;
    DWORD style = WS_POPUP, exStyle = WS_EX_TOOLWINDOW;
    bool topmost = false, noActivate = false, clickThrough = false;
    HWND owner = nullptr;
};

// Critically damped motion for values that are painted, such as a scroll position.
struct Glide {
    float value = 0, speed = 0;
    LONGLONG last = 0;
    bool moving = false;
    bool step(float to, float periodMs); // true while there is still way to go
};

class Window {
public:
    Window() = default;
    virtual ~Window();
    Window(const Window&) = delete;

    void create(const WindowOptions& o, const RECT& screenPx);
    void destroy();
    HWND hwnd = nullptr;
    float scale = 1;
    wuc::ContainerVisual root{ nullptr };
    Surface content;                                  // painted by paint()

    void addGlass(Glass::Kind kind, float radiusDip, const RectF& dip); // behind the content
    std::unique_ptr<Glass> glass;
    void attachContent(wuc::ContainerVisual parent);  // moves content into another visual

    virtual void paint(Ui&) {}
    virtual bool onKey(int vk, bool ctrl, bool shift, bool alt) { return false; }
    virtual void onWheel(float notches, float x, float y) {}
    virtual void onBackground(float x, float y, bool right) {} // press outside every control
    virtual void onPointer(float x, float y) {}
    virtual void onLeave() {}
    virtual RectF hitArea() const { return client(); } // without the room for a shadow
    bool passive() const { return hwnd && (GetWindowLongW(hwnd, GWL_EXSTYLE) & (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) == WS_EX_NOACTIVATE; } // the bar and the dock
    virtual void onDeactivate() {}
    virtual void onSize() {}
    virtual void onDpi() {}
    virtual void onThemeChanged() {}
    virtual void onDrop(const std::vector<std::wstring>& files) {}
    virtual std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) { return {}; }

    void invalidate();
    void nextFrame();                                 // paints again with the next refresh of the screen
    void letThrough(bool on);                         // pointer input passes to what is behind
    void paintNow();
    void show(bool activate);
    void hide();
    bool visible() const { return hwnd && IsWindowVisible(hwnd); }
    RectF client() const;                             // dip
    POINT toScreen(float x, float y) const;
    RECT toScreen(const RectF& r) const;
    int px(float dip) const { return static_cast<int>(std::lround(dip * scale)); }

    void setFocus(const std::string& id, bool showRing = true);
    const Control* find(const std::string& id) const;
    const Control* at(float x, float y) const;
    const std::vector<Control>& controls() const { return controls_; }
    bool activate(const std::string& id);             // as if clicked
    std::string hover, press, focus;
    bool ring = false;                                // keyboard focus is showing
    EditState* editing = nullptr;
    std::function<void()> editChanged;
    void editNotify();
    void tooltip(const Control* c);

private:
    friend class Ui;
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT m, WPARAM w, LPARAM l);
    bool defaultKey(int vk, bool ctrl, bool shift);
    bool editKey(int vk, bool ctrl, bool shift);
    void moveFocus(int dx, int dy);
    void cycleFocus(bool back);
    int editHit(float x) const;
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    std::vector<Control> controls_;
    std::map<std::string, Glide> eased_;
    bool dirty_ = false, frame_ = false, tracking_ = false, dragging_ = false, clickThrough_ = false;
    float downX_ = 0, downY_ = 0, held_ = 0;
    RectF editRect_;
    winrt::event_token redraw_{};
    winrt::com_ptr<IRawElementProviderSimple> provider_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

// Small frosted label that appears after a pause over a control with a tip.
void hideTooltip();

struct MenuItem {
    std::wstring text;
    std::string icon;
    std::function<void()> click;
    bool enabled = true, checked = false;
    std::wstring shortcut;
    static MenuItem separator() { return {}; }
    bool isSeparator() const { return text.empty(); }
};
// Opens a frosted menu. `above` grows upwards from the point, as the dock needs.
void showMenu(std::vector<MenuItem> items, POINT screen, bool above, HWND owner, bool keyboard = false);
bool menuOpen();
void closeMenu(bool giveBack = true); // false when something else opens in its place
extern std::function<void()> menuClosed;
extern std::function<void()> giveFocusBack; // returns the keyboard to the app that had it
// Keeps a window alive while it fades away. It no longer takes input.
void retire(std::unique_ptr<Window> w, int afterMs);

// Re-reads Windows settings and updates every window.
void refreshTheme();
RECT monitorRect(HMONITOR m, bool work);
float monitorScale(HMONITOR m);

} // namespace vt
