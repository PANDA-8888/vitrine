// Widget library, desktop placement and the renderer shared by desktop and island.
#pragma once
#include "shell.h"
#include "../core/widget.h"

namespace vt {

struct InstalledWidget {
    widget::Package package;
    std::wstring folder;
    bool builtIn = false;
    std::map<std::string, Pixels> images; // decoded on first use
};
using WidgetRef = std::shared_ptr<InstalledWidget>;

// Draws a layout tree. `prefix` keeps control ids unique.
class WidgetRenderer {
public:
    WidgetRenderer(WidgetRef w, Json settings) : widget(std::move(w)), settings(std::move(settings)) {}
    void paint(Ui& ui, const widget::Node& root, RectF r);
    std::set<std::string> providers() const;
    void sample(); // records graph history; called on "system" updates
    WidgetRef widget;
    Json settings; // values chosen by the user
private:
    struct Size { float w, h; };
    Json lookup(const std::string& path) const;
    Size measure(const widget::Node& n, float maxW);
    void draw(Ui& ui, const widget::Node& n, RectF r, const std::string& id);
    Color color(const std::string& c) const;
    std::map<const widget::Node*, std::vector<float>> history_;
};

class Widgets {
public:
    static Widgets& get();
    void start();                 // loads the library and opens placed widgets
    void stop();
    void reload();
    const std::vector<WidgetRef>& library() const { return library_; }
    WidgetRef find(const std::string& id) const;
    std::vector<std::unique_ptr<Module>> islandModules();

    std::wstring import(const std::wstring& path);                       // returns an error for the user, or nothing
    std::wstring exportTo(const std::string& id, const std::wstring& path);
    void uninstall(const std::string& id);
    std::wstring createFromExample(std::wstring& folder);                // copies the example for editing

    void place(const std::string& id);                                   // adds one to the desktop
    void removePlaced(const std::string& instance);
    void configure(const std::string& instance);
    void visibilityChanged();
private:
    struct Placed;
    struct Configure;
    WidgetRef loadFolder(const std::wstring& folder, bool builtIn, std::wstring* error = nullptr);
    void openPlaced();
    void savePlaced();
    std::vector<WidgetRef> library_;
    std::vector<std::unique_ptr<Placed>> placed_;
    void followDesktop();
    Timer settle_;
    std::unique_ptr<Configure> configure_;
    bool loaded_ = false;
};

} // namespace vt
