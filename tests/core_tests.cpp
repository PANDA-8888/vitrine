#include "../src/core/calc.h"
#include "../src/core/lens.h"
#include "../src/core/snap.h"
#include "../src/core/text.h"
#include "../src/core/widget.h"
#include "../third_party/miniz/miniz.h"
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <random>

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

static void calculator() {
    using namespace vt::calc;
    auto is = [](const char* s, const char* want, bool deg = true) { auto r = evaluate(s, deg); auto got = r ? show(r.value) : r.error; ++checks; if (got != want) { ++failures; std::printf("FAIL %s gives %s, not %s\n", s, got.c_str(), want); } };
    is("0.1+0.2", "0.3"); is("1/3", "0.333333333333333"); is("2+3*4", "14"); is("-2^2", "-4"); is("2^-1", "0.5"); is("2^3^2", "512"); is("200+10%", "220"); is("200-10%", "180");
    is("200*10%", "20"); is("50%", "0.5"); is("100+10%*2", "100.2"); is("5!", "120"); is("sin(30)", "0.5"); is("sin(180)", "0"); is("cos(90)", "0"); is("tan(45)", "1"); is("2(3+4)", "14"); is("2pi", "6.28318530717959");
    is("(1+2", "3"); is("7mod3", "1"); is("-7mod3", "2"); is("(-8)^(1/3)", "-2"); is("1e21+0", "1e21"); is("2.5e-12", "2.5e-12"); is("123456789*1000", "123456789000"); is("999999999999999", "999999999999999"); is("sqrt(2)^2", "2"); is("asin(1)", "90");
    is("sin(pi/2)", "1", false); is("1000000*1000000", "1000000000000"); is("0.00001", "0.00001"); is("3-3", "0"); is("-(5)", "-5"); is("9.95*100", "995"); is("2+2*50%", "3");
    for (auto* bad : { "", "1/0", "2+", "1..2", ")", "foo(2)", "sqrt(-1)", "1 2", "200!", "ln(0)", "tan(90)", "2)" }) CHECK(!evaluate(bad));
    CHECK(!evaluate(std::string(5000, '(')));
    CHECK(!evaluateBits(std::string(5000, '-'), 10));
    CHECK(evaluateBits("FF&F0|1", 16).value == 0xF1 && evaluateBits("1<<4", 10).value == 16 && evaluateBits("~0", 10).value == -1 && evaluateBits("101+1", 2).value == 6);
    CHECK(evaluateBits("-9", 10).value == -9 && evaluateBits("-9%4", 10).value == -1 && !evaluateBits("1/0", 10) && !evaluateBits("2", 2) && evaluateBits("FFFFFFFFFFFFFFFF", 16).value == -1 && !evaluateBits("10000000000000000", 16));
    CHECK(showBits(-1, 16) == "FFFFFFFFFFFFFFFF" && showBits(10, 2) == "1010" && showBits(-5, 10) == "-5" && showBits(0, 8) == "0");
}

static void editor() {
    using namespace vt::text;
    Str s;
    Encoding e;
    CHECK(decode("h\xC3\xA9\xF0\x9F\x98\x80", s, e) && e == Encoding::Utf8 && s == u"h\u00e9\U0001F600" && encode(s, e) == "h\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(decode("\xEF\xBB\xBFx", s, e) && e == Encoding::Utf8Bom && encode(s, e) == "\xEF\xBB\xBFx");
    for (auto x : { Encoding::Utf16le, Encoding::Utf16be }) { auto b = encode(u"a\u4e2d\n", x); CHECK(decode(b, s, e) && e == x && s == u"a\u4e2d\n"); }
    for (auto* bad : { "\xC3", "\x80", "\xC0\x80", "\xE0\x80\x80", "\xED\xA0\x80", "\xF5\x80\x80\x80", "caf\xE9", "\xF0\x9F\x98" }) CHECK(!decode(bad, s, e));
    for (auto* t : { u"a\r\nb\r\n", u"a\nb", u"a\rb\r", u"a\r\nb\nc\r", u"", u"one" }) { Str x = t; auto k = unifyEndings(x); CHECK(applyEndings(x, k) == t); CHECK(k == Ending::Mixed || x.find(u'\r') == Str::npos); }
    Document d;
    d.load(u"one\ntwo\n");
    CHECK(d.lines() == 3 && d.row(1) == u"two" && d.row(2).empty() && !d.dirty());
    d.replace(3, 3, u"a", true); d.replace(4, 4, u"b", true); d.replace(5, 5, u" ", true); d.replace(6, 6, u"c", true);
    size_t a, b;
    CHECK(d.undo(a, b) && d.text() == u"oneab\ntwo\n" && d.undo(a, b) && d.text() == u"one\ntwo\n" && !d.dirty() && d.redo(a, b) && d.redo(a, b) && !d.redo(a, b) && d.text() == u"oneab c\ntwo\n" && d.dirty());
    d.markSaved(); CHECK(!d.dirty()); d.undo(a, b); CHECK(d.dirty()); d.redo(a, b); CHECK(!d.dirty());
    auto hits = findAll(u"Cat cat concat", { u"cat", false, true });
    CHECK(hits.size() == 2 && findAll(u"Cat cat concat", { u"cat", true, false }).size() == 2 && findAll(u"aaa", { u"aa" }).size() == 1 && findAll(u"\u00c9T\u00c9", { u"\u00e9t\u00e9" }).size() == 1);
    d.load(u"x1x2x3"); d.replaceAll(findAll(d.text(), { u"x" }), u"yy"); CHECK(d.text() == u"yy1yy2yy3" && d.undo(a, b) && d.text() == u"x1x2x3");
    d.load(u"ab cd\nef"); CHECK((d.word(0, 1) == 3 && d.word(5, 1) == 6 && d.word(5, -1) == 3 && d.wordAt(4) == std::pair<size_t, size_t>(3, 5)));
    // The quick index after any edits must equal one that is built from nothing.
    std::mt19937 r(7);
    d.load({});
    for (int i = 0; i < 4000; ++i) {
        size_t n = d.size(), from = r() % (n + 1), to = std::min(n, from + (r() % 4 ? r() % 6 : r() % 9000));
        Str in;
        for (size_t k = r() % 50 ? r() % 8 : 9000 + r() % 3000; k-- > 0;) in += r() % 5 && in.size() < 20 ? static_cast<char16_t>('a' + r() % 20) : r() % 300 ? u'z' : u'\n';
        int what = static_cast<int>(r() % 10);
        if (what == 0) d.undo(a, b); else if (what == 1) d.redo(a, b); else d.replace(from, to, in, what < 5);
        if (i % 7) continue;
        Document f;
        f.load(d.text());
        bool same = f.rows() == d.rows() && f.lines() == d.lines();
        for (size_t k = 0; same && k < f.rows(); ++k) same = f.rowStart(k) == d.rowStart(k) && f.rowIsLine(k) == d.rowIsLine(k) && f.rowEnd(k) == d.rowEnd(k);
        CHECK(same);
        if (!same) break;
    }
    while (d.undo(a, b)) {}
    CHECK(d.text().empty() && !d.dirty());
}

int main(int argc, char** argv) {
    json(); snapping(); lensing(); widgets(argc > 1 ? argv[1] : nullptr); calculator(); editor();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
