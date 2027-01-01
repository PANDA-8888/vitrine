// Glass lens: refracts a still image (the wallpaper) through a rounded slab.
// It runs on the CPU once per size or wallpaper change, so the glass costs nothing per frame.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vt::lens {

struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px; // premultiplied BGRA
};

struct Params {
    float radius = 24;     // corner radius in pixels
    float bezel = 18;      // width of the curved rim
    float depth = 26;      // slab thickness, which scales the bend
    float ior = 1.5f;
    float dispersion = 0.06f;
    int soften = 2;        // box radius applied to the flat interior
};

inline float roundedDistance(float x, float y, float w, float h, float r, float& nx, float& ny) {
    // Distance inside the edge (positive inside) and the outward normal.
    float cx = x - w / 2, cy = y - h / 2;
    float qx = std::fabs(cx) - (w / 2 - r), qy = std::fabs(cy) - (h / 2 - r);
    float sx = cx < 0 ? -1.f : 1.f, sy = cy < 0 ? -1.f : 1.f;
    if (qx > 0 && qy > 0) {
        float len = std::sqrt(qx * qx + qy * qy);
        nx = len > 0 ? sx * qx / len : 0;
        ny = len > 0 ? sy * qy / len : 0;
        return r - len;
    }
    if (qx > qy) { nx = sx; ny = 0; return r - qx; }
    nx = 0; ny = sy;
    return r - qy;
}

// Sideways bend for a ray entering the rim at `t` (0 = edge, 1 = flat interior).
inline float bend(float t, const Params& p, float ior) {
    if (t >= 1) return 0;
    t = std::max(t, 0.02f);
    float u = 1 - t;
    float u3 = u * u * u;
    float profile = std::pow(1 - u3 * u, 0.25f);         // squircle height
    float slope = u3 / std::max(profile * profile * profile, 1e-3f) * (p.depth / p.bezel);
    float in = std::atan(slope);
    float out = std::asin(std::sin(in) / ior);
    return std::tan(in - out) * p.depth * (0.35f + 0.65f * profile);
}

inline uint32_t sample(const Image& im, float x, float y) {
    x = std::clamp(x, 0.f, im.w - 1.001f);
    y = std::clamp(y, 0.f, im.h - 1.001f);
    int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    int x1 = std::min(x0 + 1, im.w - 1), y1 = std::min(y0 + 1, im.h - 1);
    int fx = static_cast<int>((x - x0) * 256), fy = static_cast<int>((y - y0) * 256);
    uint32_t a = im.px[size_t(y0) * im.w + x0], b = im.px[size_t(y0) * im.w + x1];
    uint32_t c = im.px[size_t(y1) * im.w + x0], d = im.px[size_t(y1) * im.w + x1];
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8) {
        int top = int(a >> s & 255) * (256 - fx) + int(b >> s & 255) * fx;
        int bot = int(c >> s & 255) * (256 - fx) + int(d >> s & 255) * fx;
        out |= uint32_t((top * (256 - fy) + bot * fy) >> 16) << s;
    }
    return out;
}

inline Image soften(const Image& in, int r) {
    if (r <= 0 || in.w < 2 || in.h < 2) return in;
    Image tmp = in, out = in;
    auto pass = [r](const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int n, int lines, int step, int stride) {
        for (int l = 0; l < lines; ++l) {
            int sum[4] = {};
            auto at = [&](int i) { return src[size_t(l) * stride + size_t(std::clamp(i, 0, n - 1)) * step]; };
            for (int i = -r; i <= r; ++i) for (int c = 0; c < 4; ++c) sum[c] += at(i) >> (c * 8) & 255;
            for (int i = 0; i < n; ++i) {
                uint32_t v = 0;
                for (int c = 0; c < 4; ++c) v |= uint32_t(sum[c] / (2 * r + 1)) << (c * 8);
                dst[size_t(l) * stride + size_t(i) * step] = v;
                uint32_t add = at(i + r + 1), sub = at(i - r);
                for (int c = 0; c < 4; ++c) sum[c] += int(add >> (c * 8) & 255) - int(sub >> (c * 8) & 255);
            }
        }
    };
    pass(in.px, tmp.px, in.w, in.h, 1, in.w);
    pass(tmp.px, out.px, in.h, in.w, in.w, 1);
    return out;
}

// `src` covers the slab plus `pad` pixels on every side.
inline Image refract(const Image& src, int w, int h, int pad, const Params& p) {
    Image soft = soften(src, p.soften);
    Image out{ w, h, std::vector<uint32_t>(size_t(w) * h) };
    float r = std::min({ p.radius, w / 2.f, h / 2.f });
    float iorR = p.ior * (1 - p.dispersion), iorB = p.ior * (1 + p.dispersion);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        float nx, ny, d = roundedDistance(x + .5f, y + .5f, float(w), float(h), r, nx, ny);
        float cover = std::clamp(d + .5f, 0.f, 1.f);
        if (cover <= 0) continue;
        uint32_t c;
        float t = d / p.bezel;
        if (t >= 1) c = soft.px[size_t(y + pad) * src.w + x + pad];
        else {
            // A convex rim pulls the image in from deeper inside the slab.
            auto at = [&](float ior) { float b = bend(t, p, ior); return sample(src, x + pad - nx * b, y + pad - ny * b); };
            c = (at(p.ior) & 0xFF00FF00u) | (at(iorR) & 0x00FF0000u) | (at(iorB) & 0x000000FFu);
            uint32_t flat = soft.px[size_t(y + pad) * src.w + x + pad];
            float k = std::clamp((t - .75f) * 4, 0.f, 1.f);
            if (k > 0) {
                uint32_t m = 0;
                for (int s = 0; s < 32; s += 8) m |= uint32_t((c >> s & 255) * (1 - k) + (flat >> s & 255) * k) << s;
                c = m;
            }
        }
        if (cover < 1) {
            uint32_t m = 0;
            for (int s = 0; s < 32; s += 8) m |= uint32_t((c >> s & 255) * cover) << s;
            c = m;
        }
        out.px[size_t(y) * w + x] = c;
    }
    return out;
}

} // namespace vt::lens
