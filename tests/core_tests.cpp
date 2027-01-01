#include "../src/core/lens.h"
#include "../src/core/snap.h"
#include "../src/core/widget.h"
#include "../third_party/miniz/miniz.h"
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <iterator>

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
template <class F> static std::string error(F f) { try { f(); } catch (const std::exception& e) { return e.what(); } return {}; }
#define REJECTS(x, part) do { auto e = error([&] { (void)(x); }); ++checks; if (e.find(part) == std::string::npos) { ++failures; std::printf("FAIL %s:%d  expected \"%s\", got \"%s\"\n", __FILE__, __LINE__, part, e.c_str()); } } while (0)

using vt::Json;
namespace w = vt::widget;

static void json() {
    Json j = Json::parse(R"({"a":[1,2.5,-3e2],"b":"x\u00e9\ud83d\ude00\n","c":true,"d":null})");
    CHECK(j["a"].items()[2].number() == -300);
    CHECK(j["b"].string() == "x\xC3\xA9\xF0\x9F\x98\x80\n");
    CHECK(Json::parse(j.dump()).dump() == j.dump());
    CHECK(Json::parse(j.dump(0)).dump() == j.dump());
    CHECK(j["missing"]["deeper"].isNull());
    for (auto* s : { "", "{", "[1,]", "{\"a\":1,\"a\":2}", "\"\\ud800\"", "01x", "nul", "1 2", "\"\x01\"", "1e999" }) CHECK(!error([&] { Json::parse(s); }).empty());
    REJECTS(Json::parse(std::string(100, '[')), "deeply");
}

static void snapping() {
    using namespace vt::snap;
    Rect work{ 0, 32, 1920, 1000 };
    Limits lim;
    auto t = layout(work, 1.0, 8, 800, 600, lim);
    CHECK(t.size() == 13);
    for (size_t i = 0; i < t.size(); ++i) {
        CHECK(t[i].pad.l >= work.l && t[i].pad.r <= work.r && t[i].pad.t >= work.t && t[i].pad.b <= work.b);
        CHECK(t[i].bounds.l >= work.l && t[i].bounds.r <= work.r && t[i].bounds.t >= work.t && t[i].bounds.b <= work.b);
        for (size_t k = i + 1; k < t.size(); ++k) {
            auto a = t[i].pad, b = t[k].pad;
            CHECK(a.r <= b.l || b.r <= a.l || a.b <= b.t || b.b <= a.t);
        }
    }
    Rect l = zoneBounds(Zone::Left, work, 8), r = zoneBounds(Zone::Right, work, 8);
    CHECK(r.l - l.r == 8 && l.l == 8 && r.r == 1912);
    CHECK(zoneBounds(Zone::MiddleThird, work, 9).l - zoneBounds(Zone::FirstThird, work, 9).r == 9);
    lim.minW = 1200;
    Rect right = fit(r, work, 0, 0, lim);
    CHECK(right.w() == 1200 && right.r == r.r);
    Rect left = fit(l, work, 0, 0, lim);
    CHECK(left.w() == 1200 && left.l == l.l);
    lim = {};
    lim.maxW = 500; lim.maxH = 400;
    CHECK(fit(r, work, 0, 0, lim).r == r.r);
    lim = {}; lim.resizable = false;
    CHECK(layout(work, 1, 8, 300, 200, lim).size() == 7);
    CHECK(fit(r, work, 300, 200, lim).w() == 300);
    lim = {}; lim.minW = 3000;
    CHECK(fit(r, work, 0, 0, lim).l == work.l); // cannot fit: stays anchored to the left edge
    Rect tall{ -1080, -500, 0, 1420 }; // portrait monitor at negative coordinates, 150 percent
    auto p = layout(tall, 1.5, 12, 800, 600, {});
    bool bottom = false;
    for (auto& x : p) { CHECK(x.bounds.l >= tall.l && x.bounds.r <= tall.r); bottom |= x.zone == Zone::Bottom; }
    CHECK(bottom);
    auto& first = t.front();
    CHECK(hit(t, first.pad.l + 2, first.pad.t + 2, 10) == 0);
    CHECK(hit(t, 960, 500, 10) == -1);
}

static void lensing() {
    using namespace vt::lens;
    int pad = 30, W = 200, H = 64;
    Image src{ W + 2 * pad, H + 2 * pad, {} };
    for (int y = 0; y < src.h; ++y) for (int x = 0; x < src.w; ++x) src.px.push_back(0xFF000000u | uint32_t(x % 256) << 8);
    Image out = refract(src, W, H, pad, {});
    CHECK(out.px[0] == 0); // outside the rounded corner
    auto g = [&](int x) { return int(out.px[size_t(H / 2) * W + x] >> 8 & 255); };
    CHECK(std::abs(g(100) - 130) <= 1); // flat interior is undistorted
    CHECK(g(4) > 4 + pad + 2);          // rim pulls the image from further in
    Params p;
    CHECK(bend(.1f, p, p.ior) > bend(.5f, p, p.ior) && bend(1, p, p.ior) == 0);
}

static w::Files sample() {
    return { { "manifest.json", R"({"format":1,"id":"me.test","name":"T","version":"1.0","data":["clock","timer"],"island":true,
        "settings":[{"id":"label","title":"Label","type":"text","default":"hi"}],"layout":"layout.json","compact":"layout.json"})" },
        { "layout.json", R"({"type":"column","children":[{"type":"text","text":"{settings.label} {clock.time|upper}"},
        {"type":"progress","value":"{timer.progress}"},{"type":"button","icon":"play","action":"timer.start:60","when":"!timer.active"}]})" } };
}
static w::Files with(const std::string& file, const std::string& from, const std::string& to) {
    auto f = sample();
    auto& s = f[file];
    auto at = s.find(from);
    if (at == std::string::npos) std::printf("bad test replacement %s\n", from.c_str());
    else s.replace(at, from.size(), to);
    return f;
}

static void widgets(const char* dir) {
    auto f = sample();
    auto bytes = w::writePackage(f);
    auto p = w::readPackage(bytes);
    CHECK(p.manifest.id == "me.test" && p.files == f && p.manifest.layout.children.size() == 3);
    auto look = [](const std::string& k) -> Json {
        if (k == "settings.label") return "yo";
        if (k == "clock.time") return "9:41 am";
        if (k == "timer.progress") return 0.123456789;
        if (k == "timer.active") return true;
        return {};
    };
    auto& c = p.manifest.layout.children;
    CHECK(w::expand(c[0].text, look) == "yo 9:41 AM");
    CHECK(w::evaluate(c[1].value, look) == 0.123456789);
    CHECK(!w::truthy(c[2].when, look));
    REJECTS(w::validate(with("manifest.json", "\"format\":1", "\"format\":2")), "newer version");
    REJECTS(w::validate(with("manifest.json", "\"version\"", "\"script\":\"x\",\"version\"")), "unknown property");
    REJECTS(w::validate(with("manifest.json", "me.test", "../evil.x")), "widget id");
    REJECTS(w::validate(with("manifest.json", "me.test", "con.x")), "widget id");
    REJECTS(w::validate(with("manifest.json", "[\"clock\",\"timer\"]", "[\"timer\"]")), "does not list");
    REJECTS(w::validate(with("layout.json", "{clock.time|upper}", "{clock.nope}")), "unknown data");
    REJECTS(w::validate(with("layout.json", "{clock.time|upper}", "{clock.time")), "unmatched");
    REJECTS(w::validate(with("layout.json", "timer.start:60", "open:file:///c:/x.exe")), "unsupported action");
    REJECTS(w::validate(with("layout.json", "timer.start:60", "timer.start:0")), "seconds");
    REJECTS(w::validate(with("layout.json", "\"progress\"", "\"iframe\"")), "unknown type");
    auto exe = f; exe["a.exe"] = "MZ";
    REJECTS(w::validate(exe), "not an allowed file type");
    auto fake = f; fake["a.png"] = "MZ";
    REJECTS(w::validate(fake), "not a PNG");
    auto deep = f; deep["layout.json"] = "";
    for (int i = 0; i < 14; ++i) deep["layout.json"] += R"({"type":"column","children":[)";
    deep["layout.json"] += R"({"type":"spacer"})";
    for (int i = 0; i < 14; ++i) deep["layout.json"] += "]}";
    REJECTS(w::validate(deep), "deeply");
    { // a zip made by Windows PowerShell 5.1 has backslashes in its names
        auto g = f; g["sub/extra.json"] = "{}";
        std::string b = w::writePackage(g);
        for (size_t at; (at = b.find("sub/extra.json")) != std::string::npos;) b[at + 3] = '\\';
        CHECK(w::readPackage(b).files == g);
    }
    for (std::string evil : { "..\\x.json", "../x.json", "C:\\x.json", "a//b.json", "/x.json", "a/../../x.json", "nul.json", "x.json.", "sub/COM1.txt" }) {
        mz_zip_archive z{}; void* mem; size_t n;
        mz_zip_writer_init_heap(&z, 0, 0);
        for (auto& [k, v] : f) mz_zip_writer_add_mem(&z, k.c_str(), v.data(), v.size(), 6);
        if (!mz_zip_writer_add_mem(&z, evil.c_str(), "{}", 2, 6)) { mz_zip_writer_end(&z); continue; }
        mz_zip_writer_finalize_heap_archive(&z, &mem, &n);
        std::string b(static_cast<char*>(mem), n);
        mz_free(mem); mz_zip_writer_end(&z);
        REJECTS(w::readPackage(b), "unsafe");
    }
    REJECTS(w::readPackage("not a zip"), "not a widget package");
    for (size_t i = 0; i < bytes.size(); i += 7) { auto b = bytes; b[i] ^= 0x5A; error([&] { w::readPackage(b); }); } // must not crash
    int shipped = 0;
    if (dir && std::filesystem::exists(dir)) for (auto& d : std::filesystem::directory_iterator(dir)) {
        if (!d.is_directory()) continue;
        w::Files files;
        for (auto& e : std::filesystem::recursive_directory_iterator(d.path())) if (e.is_regular_file()) {
            std::ifstream in(e.path(), std::ios::binary);
            files[std::filesystem::relative(e.path(), d.path()).generic_string()] = { std::istreambuf_iterator<char>(in), {} };
        }
        auto e = error([&] { w::validate(files); });
        if (!e.empty()) std::printf("%s: %s\n", d.path().string().c_str(), e.c_str());
        CHECK(e.empty());
        ++shipped;
    }
    std::printf("%d shipped widgets validated\n", shipped);
}

int main(int argc, char** argv) {
    json(); snapping(); lensing(); widgets(argc > 1 ? argv[1] : nullptr);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
