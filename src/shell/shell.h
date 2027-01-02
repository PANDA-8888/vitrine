// The parts of the always-running shell.
#pragma once
#include "../ui/window.h"
#include "apps.h"
#include "hub.h"

namespace vt {

// Reserves a strip of the screen edge, through Explorer's AppBar service or the work area.
class AppBar {
public:
    void attach(HWND h, UINT edge, int px);
    void detach();
    std::optional<LRESULT> message(UINT m, WPARAM w, LPARAM l, const std::function<void()>& moved, const std::function<void(bool)>& fullscreen);
    void place(int px);
private:
    HWND hwnd_ = nullptr;
    UINT edge_ = ABE_TOP;
    int px_ = 0;
    bool registered_ = false, busy_ = false;
};

// Decides when the menu bar with the notch and the dock are on screen. Both slide away from the
// edge they belong to and come back when the pointer rests against it.
class Edges {
public:
    static Edges& get();
    void start();
    void stop();
    void update();                 // windows moved, opened, closed or changed size
    void updateSoon() { if (!soon_.running()) soon_.start(15, [this] { update(); }, false); }
    void layout();
    void reveal(bool top, int holdMs = 0); // as if the pointer had gone to the edge
    void fullscreenApp(bool on) { fullscreenApp_ = on; updateSoon(); }
    bool yields() const { return yield_; }      // the bar's strip belongs to a maximized window
    static RECT workArea(HMONITOR m);           // where windows and widgets go: always clear of the bar
    bool covered() const { return covered_; }   // an app fills the main screen
    bool underBar() const { return covered_ || touched_; } // an app reaches under the menu bar
    bool shown(bool top) const { return top ? bar_ : dock_; }
private:
    struct Edge;
    void fit();
    void apply();
    void slide(bool top, bool on);
    void watch();
    std::unique_ptr<Edge> edges_[2];
    Timer soon_, watch_, gone_[2];
    bool bar_ = false, dock_ = false, covered_ = false, fullscreenApp_ = false, titled_ = false, game_ = false, yield_ = false, touched_ = false;
    bool revealed_[2]{};
    ULONGLONG until_[2]{};
    HWINEVENTHOOK hook_ = nullptr;
    DWORD hooked_ = 0;
};

class Dock : public Window {
public:
    void open();
    void layout();
    void sync(bool animate = true);
    void followReplacements(); // pins, after an app was chosen over another
    void focusKeyboard();
    void setPinned(const std::wstring& key, bool pinned);
    void setHidden(const std::wstring& key, bool hidden);
    RECT startRect() const;
    RECT bandRect() const;
    RectF band() const;
    bool busy() const;          // a drag or a launch is under way
    void onDpi() override;      // also draws everything again
    void checkCovered();
    void refreshLens();
private:
    // Everything in the dock that the pointer's lens moves: icons, and the line between them.
    struct Tile {
        Surface icon, dot;
        wuc::ContainerVisual holder{ nullptr };
        wuc::CompositionPropertySet at{ nullptr }; // "C": the centre at rest, "S": its own size factor
        float cx = 0;                              // where "C" is or is going, in window pixels
        ~Tile();
    };
    struct Item : Tile {
        std::wstring key, name;
        bool pinned = false, active = false, minimized = false;
        std::vector<OpenWindow> windows;
        Pixels px;
        bool loading = false;
        int dotState = -1;
    };
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onLeave() override;
    void onPointer(float x, float y) override;
    void onThemeChanged() override;
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override;
    RectF slot(size_t i) const;
    void clicked(Item& i);
    void menu(Item& i, POINT p);
    void dragItem(const std::wstring& key, float x, int phase);
    void buildFixed();
    void setUp(Tile& t, bool grows);
    void paintTile(Tile& t, const Pixels& p);
    void place(Tile& t, float cx, bool animate);
    void paintDot(Item& i);
    void magnify(bool on, float x);
    void bounce(Tile& t);
    void loadIcon(Item& i);
    void saveOrder();
    std::vector<std::unique_ptr<Item>> items_;
    AppBar bar_;
    Hub::Token data_;
    Tile start_, line_, trash_;
    wuc::CompositionPropertySet lens_{ nullptr }; // "P": pointer, "A": strength, "L" and "R": the edges of the band at rest
    bool magnified_ = false;
    std::wstring dragging_;
    float dragDx_ = 0;
    int width_ = 0;
    float bandL_ = 0, bandR_ = 0;
    bool reserved_ = false;
    ULONGLONG busyUntil_ = 0;
    Pixels bin_;
    std::vector<winrt::event_token> tokens_;
};

class TopBar : public Window {
public:
    void open();
    void layout();
    void reserve();
    void focusKeyboard();
    static constexpr float kHeight = 32;
    void surroundings();        // the wallpaper or what lies behind has changed
private:
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onWheel(float n, float x, float y) override;
    void onDpi() override { layout(); }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override;
    void openMenu(const std::string& id);
    void onPointer(float x, float y) override;
    void onLeave() override;
    void onBackground(float, float, bool) override;
    void openTray();
    bool hovered_ = false;      // it opened by moving along the bar, so a first click keeps it
    std::string open_;          // the item whose menu is showing
    float luma_ = -1;           // of the wallpaper behind the bar
    bool overWindow_ = false;
    AppBar bar_;
    Hub::Token data_;
    HWND lastApp_ = nullptr;
    std::wstring appTitle_;
};

// A page of the notch's panel. Built-in pages and island-capable widgets implement this.
struct Module {
    std::string id, icon;
    std::wstring title;
    std::set<std::string> data;
    virtual ~Module() = default;
    virtual float height() const { return 170; }
    virtual void expanded(Ui& ui, RectF r) = 0;
    virtual bool busy() const { return false; }         // has something worth showing at rest
    virtual float compactWidth() const { return 200; }
    virtual void compact(Ui& ui, RectF r) = 0;
    virtual void shown(bool) {}
};

// The moving sound bars of playing music. They follow what the PC really plays. When it is silent,
// because another device plays, they move by themselves.
class Wave {
public:
    static constexpr int kBars = 6;
    static constexpr float kWide = 23, kHigh = 17;
    void create(float scale);
    void colour(Color c);
    void level(float loud, bool still); // 0 is a row of dots
    wuc::ContainerVisual visual{ nullptr };
private:
    void build();
    wuc::ShapeVisual shapes_{ nullptr };
    std::vector<wuc::CompositionLineGeometry> lines_;
    wuc::CompositionColorBrush brush_{ nullptr };
    float scale_ = 1;
};

class Island : public Window {
public:
    void open();
    void layout();
    void toggle(bool keyboard = false);
    void collapse(bool giveBack = true);
    RectF hitArea() const override { return expanded_ ? target() : client(); }
    bool expanded() const { return expanded_; }
    void show(const std::string& module);
    void reloadModules();
    std::vector<std::pair<std::string, std::wstring>> available();
    float restWidth() const { return restWidth_; }
    void hint(bool on);         // the pointer is over the notch
    static std::vector<std::string> chosen();
    static void choose(const std::vector<std::string>& ids);
private:
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onBackground(float x, float y, bool right) override;
    void onDeactivate() override;
    void onThemeChanged() override { paintCompact(); }
    void onDpi() override { layout(); }
    void onWheel(float n, float x, float y) override;
    void subscribe();
    void paintCompact();
    void animate(bool animated = true);
    Module* find(const std::string& id) const;
    Module* compactModule() const;
    RectF target() const;
    void tabMenu(const std::string& id, POINT p);
    std::vector<std::unique_ptr<Module>> modules_;
    std::string current_;
    Surface compact_;
    void wave();                // starts, stops and places the sound bars
    void beat();
    void activity(const std::string& kind);
    Wave waves_[2];             // on the closed notch and on the media page
    Timer beat_, brief_;
    float loud_ = 0, lastVolume_ = -1;
    int quiet_ = 0;
    bool lastMuted_ = false, lastCharging_ = false, powerKnown_ = false;
    std::string activity_;      // "volume" or "charging" for a moment after a change
    Pixels waveArt_;
    Surface ears_[2];           // the outward curves where the notch meets the screen edge
    wuc::ContainerVisual page_{ nullptr };
    Hub::Token data_;
    bool expanded_ = false, hint_ = false;
    float restWidth_ = 0;
};
std::vector<std::unique_ptr<Module>> builtInModules();

// Panels that open from the bar or dock and close when focus leaves.
void openStart(bool keyboard);
void openControls(RECT anchor);
void openCalendar(RECT anchor);
void closeFlyout();
void dismissFlyout(bool giveBack = false);       // fades the open panel out because something else opens
bool flyoutOpen(bool fromBar);
bool flyoutRecentlyClosed(const std::string& name);
inline constexpr wchar_t kSettingsApp[] = L"Vitrine.Settings"; // the settings window's own place in the dock
void openSettings(const std::string& page = "general", const std::wstring& notice = {}, bool bad = false);
void sessionMenuItems(std::vector<MenuItem>& out);

class Shell {
public:
    static Shell& get();
    void start(bool asSignInShell);
    void quit(int code = 0);
    void applyTransparency();
    bool quitting = false;
    void applySettings();      // after a settings change
    void wallpaperChanged();
    void openFiles(const std::wstring& args = {});
    void openWindows(const std::wstring& uri);          // a page of Settings, in ours where it has one
    void replacementsChanged();
    Dock dock;
    TopBar bar;
    Island island;
    bool signInShell = false;
    bool startOnS = false;    // Ctrl+Alt+Space belongs to another app, so Start is on Ctrl+Alt+S
    std::wstring takenKeys;   // shortcuts that another app holds
    bool taskbarWanted = false; // shown for its notification icons
    bool fullscreen = false;
private:
    Timer wallpaper_, look_;
    std::wstring wallpaperKey_;
    int looks_ = 0;
    void lookAtWallpaper();
};

bool startsAtSignIn();
void setStartsAtSignIn(bool on);

} // namespace vt
