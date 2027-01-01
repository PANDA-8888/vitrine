// Snap targets and live previews while an app window is dragged.
#pragma once
#include "../ui/window.h"
#include "../core/snap.h"

namespace vt {

class Snapper {
public:
    static Snapper& get();
    void start();
    void stop();
    struct Result { HWND hwnd = nullptr; snap::Rect wanted, actual; };
    Result last; // for diagnostics and tests

private:
    struct Pads;
    struct Preview;
    void begin(HWND h);
    void move();
    void end();
    void cancel();
    void enter(HMONITOR m);
    void settle(HWND h, snap::Rect want, int tries);
    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    std::vector<HWINEVENTHOOK> hooks_;
    HWINEVENTHOOK moveHook_ = nullptr;
    HWND dragged_ = nullptr;
    HMONITOR monitor_ = nullptr;
    POINT origin_{};
    bool armed_ = false, active_ = false;
    snap::Limits limits_;
    int active_target_ = -1;
    float windowScale_ = 1;

    bool changedDockMoving_ = false;
    std::unique_ptr<Pads> pads_;
    std::unique_ptr<Preview> preview_;
    Timer settle_, follow_;
    RECT startSize_{};
    bool wasZoomed_ = false;
};

} // namespace vt
