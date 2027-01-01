// Snap target layout and bounds maths. No Windows types, so it can be unit tested anywhere.
#pragma once
#include <algorithm>
#include <vector>

namespace vt::snap {

struct Rect {
    int l = 0, t = 0, r = 0, b = 0;
    int w() const { return r - l; }
    int h() const { return b - t; }
    bool contains(int x, int y) const { return x >= l && x < r && y >= t && y < b; }
    Rect inflated(int d) const { return { l - d, t - d, r + d, b + d }; }
    bool operator==(const Rect&) const = default;
};

enum class Zone { Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight, Maximize,
                  FirstThird, MiddleThird, LastThird, FirstTwoThirds, LastTwoThirds, Center };

struct Target {
    Zone zone;
    Rect pad;    // where the user drops
    Rect bounds; // visible window bounds after the drop
};

struct Limits {
    int minW = 0, minH = 0, maxW = 1 << 30, maxH = 1 << 30;
    bool resizable = true;
};

// A fraction of the work area in twelfths, which covers halves, quarters and thirds exactly.
inline Rect slice(const Rect& work, int x0, int x1, int y0, int y1, int gap) {
    auto at = [](int lo, int size, int n) { return lo + static_cast<int>(static_cast<long long>(size) * n / 12); };
    auto lead = [&](int n) { return n == 0 ? gap : gap / 2; };
    auto trail = [&](int n) { return n == 12 ? gap : gap - gap / 2; };
    return { at(work.l, work.w(), x0) + lead(x0), at(work.t, work.h(), y0) + lead(y0),
             at(work.l, work.w(), x1) - trail(x1), at(work.t, work.h(), y1) - trail(y1) };
}

inline Rect zoneBounds(Zone z, const Rect& work, int gap) {
    bool portrait = work.h() > work.w();
    auto third = [&](int a, int b) { return portrait ? slice(work, 0, 12, a, b, gap) : slice(work, a, b, 0, 12, gap); };
    switch (z) {
    case Zone::Left: return slice(work, 0, 6, 0, 12, gap);
    case Zone::Right: return slice(work, 6, 12, 0, 12, gap);
    case Zone::Top: return slice(work, 0, 12, 0, 6, gap);
    case Zone::Bottom: return slice(work, 0, 12, 6, 12, gap);
    case Zone::TopLeft: return slice(work, 0, 6, 0, 6, gap);
    case Zone::TopRight: return slice(work, 6, 12, 0, 6, gap);
    case Zone::BottomLeft: return slice(work, 0, 6, 6, 12, gap);
    case Zone::BottomRight: return slice(work, 6, 12, 6, 12, gap);
    case Zone::FirstThird: return third(0, 4);
    case Zone::MiddleThird: return third(4, 8);
    case Zone::LastThird: return third(8, 12);
    case Zone::FirstTwoThirds: return third(0, 8);
    case Zone::LastTwoThirds: return third(4, 12);
    case Zone::Center: return slice(work, 2, 10, 1, 11, gap);
    case Zone::Maximize: break;
    }
    return work;
}

// Applies the window's own minimum and maximum size. The result keeps the work-area edge
// the zone is attached to and never leaves the work area when it can fit inside it.
inline Rect fit(const Rect& zone, const Rect& work, int curW, int curH, const Limits& lim) {
    int w = lim.resizable ? std::clamp(zone.w(), lim.minW, std::max(lim.minW, lim.maxW)) : curW;
    int h = lim.resizable ? std::clamp(zone.h(), lim.minH, std::max(lim.minH, lim.maxH)) : curH;
    auto place = [](int lo, int hi, int size, int wlo, int whi) {
        int before = lo - wlo, after = whi - hi;
        int p = before < after ? lo : before > after ? hi - size : lo + (hi - lo - size) / 2;
        return std::max(wlo, std::min(p, whi - size));
    };
    int x = place(zone.l, zone.r, w, work.l, work.r);
    int y = place(zone.t, zone.b, h, work.t, work.b);
    return { x, y, x + w, y + h };
}

inline std::vector<Target> layout(const Rect& work, double scale, int gap, int curW, int curH, const Limits& lim) {
    auto px = [&](double d) { return static_cast<int>(d * scale + 0.5); };
    const int size = px(76), inset = px(20), space = px(12);
    const int cx = (work.l + work.r) / 2, cy = (work.t + work.b) / 2;
    std::vector<Target> out;
    auto add = [&](Zone z, int x, int y) {
        Rect b = z == Zone::Maximize && lim.resizable ? work : fit(zoneBounds(z, work, gap), work, curW, curH, lim);
        out.push_back({ z, { x, y, x + size, y + size }, b });
    };
    const int L = work.l + inset, R = work.r - inset - size, T = work.t + inset, B = work.b - inset - size;
    add(Zone::TopLeft, L, T);
    add(Zone::TopRight, R, T);
    add(Zone::BottomLeft, L, B);
    add(Zone::BottomRight, R, B);
    add(Zone::Left, L, cy - size / 2);
    add(Zone::Right, R, cy - size / 2);
    if (!lim.resizable) {
        add(Zone::Center, cx - size / 2, T);
        return out;
    }
    const bool portrait = work.h() > work.w();
    if (portrait) {
        add(Zone::Top, cx - size - space / 2, T);
        add(Zone::Maximize, cx + space - space / 2, T);
        add(Zone::Bottom, cx - size / 2, B);
    } else {
        add(Zone::Maximize, cx - size - space / 2, T);
        add(Zone::Center, cx + space - space / 2, T);
    }
    const Zone row[] = { Zone::FirstTwoThirds, Zone::FirstThird, Zone::MiddleThird, Zone::LastThird, Zone::LastTwoThirds };
    const int total = 5 * size + 4 * space;
    // The thirds row only appears when it cannot collide with the corner pads.
    if (total + 2 * (inset + size + space) <= work.w() && lim.minW <= work.w() / 2) {
        int y = portrait ? B - size - space : B;
        for (int i = 0; i < 5; ++i) add(row[i], cx - total / 2 + i * (size + space), y);
    }
    return out;
}

// Index of the target under the pointer, or -1. `slop` makes pads slightly magnetic.
inline int hit(const std::vector<Target>& targets, int x, int y, int slop) {
    int best = -1;
    long long bestD = 0;
    for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
        const Rect& p = targets[i].pad;
        if (!p.inflated(slop).contains(x, y)) continue;
        long long dx = x - (p.l + p.r) / 2, dy = y - (p.t + p.b) / 2, d = dx * dx + dy * dy;
        if (best < 0 || d < bestD) { best = i; bestD = d; }
    }
    return best;
}

} // namespace vt::snap
