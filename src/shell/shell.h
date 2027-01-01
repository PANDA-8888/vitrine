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

class Dock : public Window {
public:
    void open();
    void layout();
    void sync(bool animate = true);
    void focusKeyboard();
    void setPinned(const std::wstring& key, bool pinned);
    void setHidden(const std::wstring& key, bool hidden);
    RECT startRect() const;
    RECT bandRect() const;
    void checkCovered();
    void refreshLens();
private:
    struct Item {
        std::wstring key, name;
        bool pinned = false, active = false, minimized = false;
        std::vector<OpenWindow> windows;
        Surface icon;
        wuc::ContainerVisual holder{ nullptr };
        Pixels px;
        bool loading = false;
        ~Item();
    };
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onLeave() override;
    void onPointer(float x, float y) override;
    void onThemeChanged() override;
    void onDpi() override;
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override;
    RectF band() const;
    RectF slot(size_t i) const;
    void clicked(Item& i);
    void menu(Item& i, POINT p);
    void dragItem(const std::wstring& key, float x, int phase);
    void hoverItem(int i);
    void loadIcon(Item& i);
    void saveOrder();
    std::vector<std::unique_ptr<Item>> items_;
    AppBar bar_;
    Hub::Token data_;
    int hovered_ = -1;
    std::wstring dragging_;
    float dragDx_ = 0;
    std::vector<winrt::event_token> tokens_;
};

class TopBar : public Window {
public:
    void open();
    void layout();
    void focusKeyboard();
    static constexpr float kHeight = 34;
    RECT capsule() const; // where the island rests, in screen pixels
private:
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onWheel(float n, float x, float y) override;
    void onDpi() override { layout(); }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override;
    void openMenu(const std::string& id);
    AppBar bar_;
    Hub::Token data_;
    HWND lastApp_ = nullptr;
    std::wstring appTitle_;
};

// A page of the island. Built-in pages and island-capable widgets implement this.
struct Module {
    std::string id, icon;
    std::wstring title;
    std::set<std::string> data;
    virtual ~Module() = default;
    virtual float height() const { return 170; }
    virtual void expanded(Ui& ui, RectF r) = 0;
    virtual bool busy() const { return false; }         // has something worth showing at rest
    virtual float compactWidth() const { return 132; }
    virtual void compact(Ui& ui, RectF r) = 0;
    virtual void shown(bool) {}
};

class Island : public Window {
public:
    void open();
    void layout();
    void toggle(bool keyboard = false);
    void collapse();
    bool expanded() const { return expanded_; }
    void show(const std::string& module);
    void reloadModules();
    std::vector<std::pair<std::string, std::wstring>> available();
    float restWidth() const { return restWidth_; }
    void refreshLens();
    void checkCovered();
    static std::vector<std::string> chosen();
    static void choose(const std::vector<std::string>& ids);
private:
    void paint(Ui& ui) override;
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override;
    void onBackground(float x, float y, bool right) override;
    void onDeactivate() override;
    void onThemeChanged() override;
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
    wuc::ContainerVisual page_{ nullptr };
    Hub::Token data_;
    bool expanded_ = false;
    float restWidth_ = 92;
    Timer lens_;
};
std::vector<std::unique_ptr<Module>> builtInModules();

// Panels that open from the bar or dock and close when focus leaves.
void openStart(bool keyboard);
void openControls(RECT anchor);
void openCalendar(RECT anchor);
void closeFlyout();
bool flyoutRecentlyClosed(const std::string& name);
void openSettings(const std::string& page = "general", const std::wstring& notice = {}, bool bad = false);
void sessionMenuItems(std::vector<MenuItem>& out);

class Shell {
public:
    static Shell& get();
    void start(bool asSignInShell);
    void quit(int code = 0);
    void applySettings();      // after a settings change
    void wallpaperChanged();
    void openFiles(const std::wstring& args = {});
    Dock dock;
    TopBar bar;
    Island island;
    bool signInShell = false;
    bool startOnS = false;    // Ctrl+Alt+Space belongs to another app, so Start is on Ctrl+Alt+S
    std::wstring takenKeys;   // shortcuts that another app holds
    bool taskbarWanted = false; // shown for its notification icons
    bool fullscreen = false;
    void setFullscreen(bool on);
private:
    Timer wallpaper_, look_;
    std::wstring wallpaperKey_;
    int looks_ = 0;
    void lookAtWallpaper();
};

bool startsAtSignIn();
void setStartsAtSignIn(bool on);

} // namespace vt
