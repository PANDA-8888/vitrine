// Calculator: basic, scientific, programmer and unit conversion. The whole calculation is typed and
// shown, and the result appears while typing.
#include "../core/calc.h"
#include "../ui/appwindow.h"

namespace vt {

namespace {

struct Unit { const wchar_t* name; double factor; double offset = 0; }; // value * factor + offset gives the base unit
struct Quantity { const wchar_t* name; std::vector<Unit> units; int from, to; };
const std::vector<Quantity>& quantities() {
    static const std::vector<Quantity> all = {
        { L"Length", { { L"Millimetres", .001 }, { L"Centimetres", .01 }, { L"Metres", 1 }, { L"Kilometres", 1000 }, { L"Inches", .0254 }, { L"Feet", .3048 }, { L"Yards", .9144 }, { L"Miles", 1609.344 }, { L"Nautical miles", 1852 } }, 4, 1 },
        { L"Weight", { { L"Milligrams", 1e-6 }, { L"Grams", .001 }, { L"Kilograms", 1 }, { L"Tonnes", 1000 }, { L"Ounces", .028349523125 }, { L"Pounds", .45359237 }, { L"Stone", 6.35029318 } }, 5, 2 },
        { L"Temperature", { { L"Celsius", 1, 273.15 }, { L"Fahrenheit", 5 / 9., 459.67 * 5 / 9. }, { L"Kelvin", 1 } }, 1, 0 },
        { L"Volume", { { L"Millilitres", .001 }, { L"Litres", 1 }, { L"Cubic metres", 1000 }, { L"Teaspoons (US)", .00492892159375 }, { L"Tablespoons (US)", .01478676478125 }, { L"Fluid ounces (US)", .0295735295625 }, { L"Cups (US)", .2365882365 }, { L"Pints (US)", .473176473 }, { L"Gallons (US)", 3.785411784 }, { L"Pints (UK)", .56826125 }, { L"Gallons (UK)", 4.54609 } }, 8, 1 },
        { L"Area", { { L"Square centimetres", .0001 }, { L"Square metres", 1 }, { L"Hectares", 10000 }, { L"Square kilometres", 1e6 }, { L"Square inches", .00064516 }, { L"Square feet", .09290304 }, { L"Acres", 4046.8564224 }, { L"Square miles", 2589988.110336 } }, 5, 1 },
        { L"Speed", { { L"Metres per second", 1 }, { L"Kilometres per hour", 1 / 3.6 }, { L"Miles per hour", .44704 }, { L"Knots", 1852 / 3600. }, { L"Feet per second", .3048 } }, 2, 1 },
        { L"Time", { { L"Milliseconds", .001 }, { L"Seconds", 1 }, { L"Minutes", 60 }, { L"Hours", 3600 }, { L"Days", 86400 }, { L"Weeks", 604800 }, { L"Years", 31557600 } }, 3, 2 },
        { L"Data", { { L"Bits", .125 }, { L"Bytes", 1 }, { L"Kilobytes", 1e3 }, { L"Megabytes", 1e6 }, { L"Gigabytes", 1e9 }, { L"Terabytes", 1e12 }, { L"Kibibytes", 1024 }, { L"Mebibytes", 1048576 }, { L"Gibibytes", 1073741824 }, { L"Tebibytes", 1099511627776 } }, 4, 8 },
        { L"Energy", { { L"Joules", 1 }, { L"Kilojoules", 1000 }, { L"Calories", 4.184 }, { L"Kilocalories", 4184 }, { L"Watt-hours", 3600 }, { L"Kilowatt-hours", 3.6e6 }, { L"BTU", 1055.05585262 } }, 3, 1 },
        { L"Pressure", { { L"Pascals", 1 }, { L"Kilopascals", 1000 }, { L"Bar", 1e5 }, { L"PSI", 6894.757293168 }, { L"Atmospheres", 101325 }, { L"Millimetres of mercury", 133.322387415 } }, 3, 2 },
        { L"Angle", { { L"Degrees", 1 }, { L"Radians", 57.29577951308232 }, { L"Gradians", .9 }, { L"Turns", 360 } }, 0, 1 },
    };
    return all;
}

// How a calculation looks: proper signs, and groups of three digits.
std::wstring pretty(const std::string& s, int base = 10) {
    std::wstring o;
    for (size_t i = 0; i < s.size();) {
        auto starts = [&](const char* w) { return s.compare(i, strlen(w), w) == 0; };
        auto digit = [&](char c) { return (c >= '0' && c <= '9') || (base == 16 && c >= 'A' && c <= 'F'); };
        if (digit(s[i])) {
            size_t e = i;
            while (e < s.size() && digit(s[e])) ++e;
            bool fraction = i && s[i - 1] == '.', power = base == 10 && i && (s[i - 1] == 'e' || (i > 1 && s[i - 2] == 'e'));
            size_t n = e - i, each = base == 10 || base == 8 ? 3 : 4;
            for (size_t k = 0; k < n; ++k) { o += static_cast<wchar_t>(s[i + k]); if (!fraction && !power && k + 1 < n && (n - k - 1) % each == 0) o += base == 10 ? L',' : L' '; }
            i = e;
            continue;
        }
        static const std::pair<const char*, const wchar_t*> words[] = { { "sqrt(", L"√(" }, { "cbrt(", L"∛(" }, { "asin", L"sin⁻¹" }, { "acos", L"cos⁻¹" }, { "atan", L"tan⁻¹" }, { "mod", L" mod " }, { "pi", L"π" }, { "<<", L" « " }, { ">>", L" » " }, { "*", L"×" }, { "/", L"÷" }, { "-", L"−" } };
        bool found = false;
        for (auto& [w, p] : words) if (starts(w)) { o += p; i += strlen(w); found = true; break; }
        if (found) continue;
        if (base != 10 && strchr("&|^%", s[i])) { o += L' '; o += static_cast<wchar_t>(s[i]); o += L' '; }
        else if (static_cast<unsigned char>(s[i]) >= 0x80) { size_t e = i; while (e < s.size() && static_cast<unsigned char>(s[e]) >= 0x80) ++e; o += widen(s.substr(i, e - i)); i = e; continue; }
        else o += static_cast<wchar_t>(s[i]);
        ++i;
    }
    return o;
}

struct Key { const char* label; const char* put; int look; float wide = 1; const wchar_t* name = nullptr; }; // look: 0 digit, 1 tool, 2 operator, 3 equals

} // namespace

class CalculatorWindow : public AppWindow {
public:
    std::string mode = "basic", expr, error;
    std::wstring above;              // what the shown result came from
    bool done = false, degrees = true, history = false;
    int base = 10;
    double answer = 0;
    struct Past { std::string expr, result; int base; };
    std::vector<Past> past;
    Scroller scroll;
    size_t quantity = 0;
    int from = 4, to = 1;
    EditState amount;
    RectF list;

    void open() {
        auto& s = Settings::get();
        mode = s["calcMode"].string("basic");
        if (mode != "scientific" && mode != "programmer" && mode != "convert") mode = "basic";
        degrees = s.flag("calcDegrees", true);
        auto [w, h] = sizeFor();
        openFrame(L"Calculator", L"", w, h, 290, 440); // each mode has its own size, so none is remembered
        titleHeight = 46;
        amount.set(L"1");
    }
    void arguments(const std::wstring&, bool) override {}
    std::pair<float, float> sizeFor() const { return mode == "scientific" ? std::pair{ 620.f, 500.f } : mode == "programmer" ? std::pair{ 430.f, 620.f } : mode == "convert" ? std::pair{ 380.f, 460.f } : std::pair{ 320.f, 520.f }; }
    void setMode(const std::string& m) {
        if (m == mode) return;
        mode = m;
        expr.clear(); above.clear(); error.clear(); done = false; history = false;
        Settings::get().load();
        Settings::get().set("calcMode", m);
        if (!IsZoomed(hwnd)) { auto [w, h] = sizeFor(); RECT r; GetWindowRect(hwnd, &r); RECT c; GetClientRect(hwnd, &c); int dx = (r.right - r.left) - c.right, dy = (r.bottom - r.top) - c.bottom; SetWindowPos(hwnd, nullptr, 0, 0, px(w) + dx, px(h) + dy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
        focus.clear(); editing = nullptr;
        invalidate();
    }

    // ---- Typing ------------------------------------------------------------------------

    bool whole() const { return mode == "programmer"; }
    void put(const std::string& s) {
        error.clear();
        bool op = s.size() <= 2 && strchr("+-*/^%!&|<>m", s[0]) && s != "mod(";
        if (s == "mod" || s[0] == '^') op = true;
        if (done) { if (!op) expr.clear(); above.clear(); done = false; }
        if (expr.size() > 400) { MessageBeep(MB_OK); return; }
        // A second operator takes the place of the first. A minus after × or ÷ is a sign.
        auto isOp = [&](char c) { return strchr(whole() ? "+-*/&|^%" : "+-*/^", c) != nullptr; };
        if (op && s != "!" && !(s == "%" && !whole()) && !expr.empty() && isOp(expr.back())) {
            if (s != "-" || expr.back() == '-' || expr.back() == '+') while (!expr.empty() && isOp(expr.back())) expr.pop_back();
        }
        if (op && expr.empty() && s != "-") expr = "0";
        expr += s;
        invalidate();
    }
    void equals() {
        if (expr.empty()) return;
        std::string shown;
        if (whole()) { auto r = calc::evaluateBits(expr, base); if (!r) { error = r.error; invalidate(); return; } shown = calc::showBits(r.value, base == 10 ? 10 : base); }
        else { auto r = calc::evaluate(expr, degrees, answer); if (!r) { error = r.error; invalidate(); return; } answer = r.value; shown = calc::show(r.value); }
        if (shown != expr) { past.insert(past.begin(), { expr, shown, whole() ? base : 10 }); if (past.size() > 200) past.pop_back(); }
        above = pretty(expr, whole() ? base : 10) + L" =";
        expr = shown;
        done = true;
        scroll.set(0);
        invalidate();
    }
    void back() {
        error.clear();
        if (done) { clear(); return; }
        for (auto* w : { "asin(", "acos(", "atan(", "sqrt(", "cbrt(", "sinh(", "cosh(", "tanh(", "sin(", "cos(", "tan(", "log(", "ln(", "abs(", "mod", "Ans", "pi", "<<", ">>" }) if (size_t n = strlen(w); expr.size() >= n && !expr.compare(expr.size() - n, n, w)) { expr.resize(expr.size() - n); invalidate(); return; }
        if (!expr.empty()) expr.pop_back();
        invalidate();
    }
    void clear() { expr.clear(); above.clear(); error.clear(); done = false; invalidate(); }
    void negate() { // of the last number
        if (expr.empty()) { put("-"); return; }
        size_t i = expr.size();
        while (i && (isdigit(static_cast<unsigned char>(expr[i - 1])) || expr[i - 1] == '.' || (whole() && isxdigit(static_cast<unsigned char>(expr[i - 1]))))) --i;
        if (i == expr.size()) { MessageBeep(MB_OK); return; }
        if (i && expr[i - 1] == '-' && (i == 1 || strchr("(+-*/^", expr[i - 2]))) expr.erase(i - 1, 1);
        else if (i && expr[i - 1] == '-') expr[i - 1] = '+';
        else if (i && expr[i - 1] == '+') expr[i - 1] = '-';
        else expr.insert(i, "-");
        error.clear();
        if (done) { above.clear(); answer = -answer; }
        invalidate();
    }
    void setBase(int b) {
        if (b == base) return;
        auto r = calc::evaluateBits(expr, base);
        base = b;
        expr = expr.empty() || !r ? "" : calc::showBits(r.value, b);
        above.clear(); error.clear();
        done = !expr.empty();
        invalidate();
    }
    void press(const Key& k) {
        std::string p = k.put;
        if (p == "=") equals(); else if (p == "back") back(); else if (p == "clear") clear(); else if (p == "sign") negate();
        else if (p == "deg") { degrees = !degrees; Settings::get().load(); Settings::get().set("calcDegrees", degrees); invalidate(); }
        else put(p);
    }
    std::string live() { // the result so far, when there is one worth showing
        if (done || expr.empty()) return {};
        std::string s;
        if (whole()) { if (auto r = calc::evaluateBits(expr, base)) s = calc::showBits(r.value, base); }
        else if (auto r = calc::evaluate(expr, degrees, answer)) s = calc::show(r.value);
        return s == expr ? "" : s;
    }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client();
        page(ui, r);
        RectF top = r.takeTop(46);
        ui.windowButtons(top.l + 18, top.t + 17, true, true);
        auto& h = ui.button("history", top.takeRight(34, 10).inset(0, 8), "timer", L"", [this] { history = !history; scroll.set(0); invalidate(); }, { .filled = history, .iconSize = 17 });
        h.name = h.tip = L"History"; h.enabled = mode != "convert";
        static const std::pair<const char*, const wchar_t*> modes[] = { { "basic", L"Basic" }, { "scientific", L"Scientific" }, { "programmer", L"Programmer" }, { "convert", L"Convert" } };
        std::wstring now;
        for (auto& [id, n] : modes) if (mode == id) now = n;
        float w = Gfx::get().measure(now, { 13, 600 }) + 34;
        RectF b = RectF::xywh(top.l + 92, top.t + 9, w, 28);
        ui.button("mode", b, "", L"", [this] {
            std::vector<MenuItem> m;
            int n = 1;
            for (auto& [id, name] : modes) m.push_back({ name, "", [this, id = std::string(id)] { setMode(id); }, true, mode == id, format(L"Ctrl+%d", n++) });
            RECT k = toScreen(Window::find("mode")->r);
            showMenu(std::move(m), { k.left, k.bottom + px(3) }, false, hwnd, ring);
        }).name = L"Mode: " + now;
        ui.text(now, { b.l + 9, b.t, b.r, b.b }, t.text, { 13, 600 });
        ui.icon("chevron", RectF::xywh(b.r - 21, b.cy() - 7, 14, 14), t.dim, 2);
        if (mode == "convert") { convert(ui, r.inset(18, 6)); return; }
        r = r.inset(14, 0);
        r.b -= 14;
        RectF d = r.takeTop(whole() ? 84.f : 96.f, 8);
        std::wstring big = expr.empty() ? L"0" : pretty(expr, whole() ? base : 10), small = !error.empty() ? widen(error) : above;
        if (small.empty()) if (auto l = live(); !l.empty()) small = L"= " + pretty(l, whole() ? base : 10);
        ui.label(small, d.takeTop(26).inset(4, 0), { .size = 15, .align = Align::End, .numeric = true }, error.empty() ? t.dim : t.bad);
        float size = 44;
        while (size > 20 && Gfx::get().measure(big, { .size = size, .weight = 300, .numeric = true }) > d.w() - 8) size -= 2;
        float over = Gfx::get().measure(big, { .size = size, .weight = 300, .numeric = true }) - (d.w() - 8);
        ui.clip(d);
        ui.text(big, { d.l + 4 - std::max(0.f, over + 6), d.t, d.r - 4, d.b }, t.text, { .size = size, .weight = 300, .align = Align::End, .numeric = true });
        ui.unclip();
        { Control c; c.id = "display"; c.r = d; c.role = Role::Text; c.name = big; c.focusable = false; ui.add(std::move(c)); }
        if (history) { paintHistory(ui, r); return; }
        if (whole()) bases(ui, r.takeTop(4 * 28, 10));
        static const std::vector<std::vector<Key>> basic = {
            { { "AC", "clear", 1, 1, L"Clear" }, { "(", "(", 1 }, { ")", ")", 1 }, { "÷", "/", 2, 1, L"Divide" } },
            { { "7", "7", 0 }, { "8", "8", 0 }, { "9", "9", 0 }, { "×", "*", 2, 1, L"Multiply" } }, { { "4", "4", 0 }, { "5", "5", 0 }, { "6", "6", 0 }, { "−", "-", 2, 1, L"Subtract" } },
            { { "1", "1", 0 }, { "2", "2", 0 }, { "3", "3", 0 }, { "+", "+", 2, 1, L"Add" } }, { { "%", "%", 0, 1, L"Percent" }, { "0", "0", 0 }, { ".", ".", 0, 1, L"Point" }, { "=", "=", 3, 1, L"Equals" } } };
        static const std::vector<std::vector<Key>> science = {
            { { "deg", "deg", 1 }, { "sin", "sin(", 1 }, { "cos", "cos(", 1 }, { "tan", "tan(", 1 }, { "AC", "clear", 1, 1, L"Clear" }, { "(", "(", 1 }, { ")", ")", 1 }, { "÷", "/", 2, 1, L"Divide" } },
            { { "x²", "^2", 1, 1, L"Square" }, { "sin⁻¹", "asin(", 1, 1, L"Inverse sine" }, { "cos⁻¹", "acos(", 1, 1, L"Inverse cosine" }, { "tan⁻¹", "atan(", 1, 1, L"Inverse tangent" }, { "7", "7", 0 }, { "8", "8", 0 }, { "9", "9", 0 }, { "×", "*", 2, 1, L"Multiply" } },
            { { "xʸ", "^", 1, 1, L"Power" }, { "√", "sqrt(", 1, 1, L"Square root" }, { "∛", "cbrt(", 1, 1, L"Cube root" }, { "1/x", "^-1", 1, 1, L"One over" }, { "4", "4", 0 }, { "5", "5", 0 }, { "6", "6", 0 }, { "−", "-", 2, 1, L"Subtract" } },
            { { "ln", "ln(", 1 }, { "log", "log(", 1 }, { "x!", "!", 1, 1, L"Factorial" }, { "mod", "mod", 1 }, { "1", "1", 0 }, { "2", "2", 0 }, { "3", "3", 0 }, { "+", "+", 2, 1, L"Add" } },
            { { "π", "pi", 1, 1, L"Pi" }, { "e", "e", 1 }, { "Ans", "Ans", 1, 1, L"Last result" }, { "±", "sign", 1, 1, L"Change sign" }, { "%", "%", 0, 1, L"Percent" }, { "0", "0", 0 }, { ".", ".", 0, 1, L"Point" }, { "=", "=", 3, 1, L"Equals" } } };
        static const std::vector<std::vector<Key>> bits = {
            { { "AND", "&", 1 }, { "OR", "|", 1 }, { "XOR", "^", 1 }, { "NOT", "~", 1 }, { "AC", "clear", 1, 1, L"Clear" } }, { { "«", "<<", 1, 1, L"Shift left" }, { "»", ">>", 1, 1, L"Shift right" }, { "(", "(", 1 }, { ")", ")", 1 }, { "÷", "/", 2, 1, L"Divide" } },
            { { "A", "A", 0 }, { "7", "7", 0 }, { "8", "8", 0 }, { "9", "9", 0 }, { "×", "*", 2, 1, L"Multiply" } }, { { "B", "B", 0 }, { "4", "4", 0 }, { "5", "5", 0 }, { "6", "6", 0 }, { "−", "-", 2, 1, L"Subtract" } },
            { { "C", "C", 0 }, { "1", "1", 0 }, { "2", "2", 0 }, { "3", "3", 0 }, { "+", "+", 2, 1, L"Add" } }, { { "D", "D", 0 }, { "E", "E", 0 }, { "F", "F", 0 }, { "0", "0", 0 }, { "=", "=", 3, 1, L"Equals" } } };
        auto& rows = whole() ? bits : mode == "scientific" ? science : basic;
        const float gap = 8;
        float kh = (r.h() - gap * (rows.size() - 1)) / rows.size(), kw = (r.w() - gap * (rows[0].size() - 1)) / rows[0].size();
        for (size_t y = 0; y < rows.size(); ++y) for (size_t x = 0; x < rows[y].size(); ++x) key(ui, RectF::xywh(r.l + x * (kw + gap), r.t + y * (kh + gap), kw, kh), rows[y][x]);
    }
    void key(Ui& ui, const RectF& b, const Key& k) {
        auto& t = theme();
        std::string id = std::string("key:") + k.put;
        bool digit = k.look == 0 && strlen(k.put) == 1 && isxdigit(static_cast<unsigned char>(k.put[0]));
        bool on = !whole() || !digit || (k.put[0] <= '9' ? k.put[0] - '0' : k.put[0] - 'A' + 10) < base;
        Color c = k.look >= 2 ? rgb(0xFF9F0A) : k.look == 1 ? (t.dark ? rgb(0xFFFFFF, .20f) : rgb(0x000000, .13f)) : (t.dark ? rgb(0xFFFFFF, .11f) : rgb(0xFFFFFF));
        if (t.highContrast) c = k.look >= 2 ? t.accent : t.surface;
        float lit = ui.ease("lit:" + id, ui.pressed(id) || flashed == id ? 1.f : ui.hot(id) ? .35f : 0.f, 160), radius = std::min(b.h() / 2, 26.f);
        if (!t.dark && k.look == 0) ui.fillRound(b.offset(0, 1), radius, rgb(0x000000, .10f * (on ? 1 : .3f)));
        ui.fillRound(b, radius, alpha(mix(c, t.dark || k.look >= 2 ? rgb(0xFFFFFF, c.a) : rgb(0x000000, std::max(c.a, .2f)), lit * (k.look >= 2 ? .35f : .18f)), on ? 1 : .4f));
        if (t.highContrast) ui.strokeRound(b, radius, t.stroke);
        std::wstring label = widen(k.label);
        if (!strcmp(k.put, "clear")) label = expr.empty() && above.empty() ? L"AC" : L"C";
        if (!strcmp(k.put, "deg")) label = degrees ? L"Deg" : L"Rad";
        Color fg = k.look >= 2 ? (t.highContrast ? t.onAccent : rgb(0xFFFFFF)) : on ? t.text : t.dim;
        ui.text(label, b, fg, { .size = k.look >= 2 ? 25.f : label.size() > 1 ? 15.5f : 21.f, .weight = k.look >= 2 ? 450 : 420, .align = Align::Center });
        if (ui.focused(id)) ui.focusRing(b, radius);
        Control x;
        x.id = id; x.r = b; x.name = k.name ? k.name : label; x.enabled = on;
        if (!strcmp(k.put, "deg")) x.name = degrees ? L"Degrees" : L"Radians";
        x.click = [this, k] { press(k); };
        ui.add(std::move(x));
    }
    void bases(Ui& ui, RectF r) {
        auto& t = theme();
        auto v = calc::evaluateBits(expr, base);
        for (auto [b, name] : { std::pair{ 16, L"HEX" }, std::pair{ 10, L"DEC" }, std::pair{ 8, L"OCT" }, std::pair{ 2, L"BIN" } }) {
            RectF l = r.takeTop(28);
            std::string id = "base" + std::to_string(b);
            if (b == base) ui.fillRound(l.inset(0, 1), 7, t.fill); else if (ui.hot(id)) ui.fillRound(l.inset(0, 1), 7, alpha(t.fill, .6f));
            if (ui.focused(id)) ui.focusRing(l.inset(0, 1), 7);
            auto s = expr.empty() ? L"0" : v ? pretty(calc::showBits(v.value, b), b) : std::wstring();
            RectF in = l.inset(10, 0);
            ui.text(name, in.takeLeft(44), b == base ? t.accent : t.dim, { 12, 650 });
            float size = 13;
            while (size > 7 && Gfx::get().measure(s, { .size = size, .numeric = true }) > in.w()) size -= .5f;
            ui.text(s, in, t.text, { .size = size, .numeric = true });
            Control c;
            c.id = id; c.r = l; c.name = std::wstring(name) + L" " + s; c.selected = b == base; c.click = [this, b = b] { setBase(b); };
            ui.add(std::move(c));
        }
    }
    void paintHistory(Ui& ui, RectF r) {
        auto& t = theme();
        RectF foot = r.takeBottom(28, 8);
        ui.button("forget", foot.takeRight(70), "", L"Clear", [this] { past.clear(); invalidate(); }, { .filled = true, .text = 12 }).enabled = !past.empty();
        list = r;
        if (past.empty()) { ui.label(L"No calculations yet", r, { .size = 13.5f, .align = Align::Center }, t.dim); return; }
        scroll.view = r.h(); scroll.extent = past.size() * 54.f;
        scroll.step(*this);
        ui.clip(r);
        size_t first = controls().size();
        for (size_t i = static_cast<size_t>(scroll.pos / 54); i < past.size() && i * 54.f - scroll.pos < r.h(); ++i) {
            auto& p = past[i];
            RectF b = RectF::xywh(r.l, r.t + i * 54.f - scroll.pos, r.w(), 54);
            std::string id = "past" + std::to_string(i);
            if (ui.hot(id)) ui.fillRound(b.inset(0, 2), 8, t.fill);
            RectF in = b.inset(12, 7);
            ui.text(pretty(p.expr, p.base), in.takeTop(18), t.dim, { .size = 12.5f, .align = Align::End, .numeric = true });
            ui.text(pretty(p.result, p.base), in, t.text, { .size = 17, .weight = 500, .align = Align::End, .numeric = true });
            Control c;
            c.id = id; c.r = b; c.role = Role::ListItem; c.name = pretty(p.expr, p.base) + L" = " + pretty(p.result, p.base);
            c.click = [this, p] { history = false; if (whole()) base = p.base; else if (p.base != 10) return; above = pretty(p.expr, p.base) + L" ="; expr = p.result; done = true; error.clear(); invalidate(); };
            ui.add(std::move(c));
        }
        ui.unclip();
        clipControls(first, r);
        scroll.bar(ui, { r.l, r.t, r.r + 10, r.b }, "pastbar");
    }

    void convert(Ui& ui, RectF r) {
        auto& t = theme();
        auto& q = quantities()[quantity];
        Rows rows{ ui, r };
        rows.group(46);
        rows.pick("quantity", L"Convert", q.name, [this] { std::vector<MenuItem> m; for (size_t i = 0; i < quantities().size(); ++i) m.push_back({ quantities()[i].name, "", [this, i] { quantity = i; from = quantities()[i].from; to = quantities()[i].to; invalidate(); }, true, i == quantity }); return m; });
        auto units = [&](int& which) { return [this, &which] { std::vector<MenuItem> m; auto& u = quantities()[quantity].units; for (int i = 0; i < static_cast<int>(u.size()); ++i) m.push_back({ u[static_cast<size_t>(i)].name, "", [this, &which, i] { which = i; invalidate(); }, true, which == i }); return m; }; };
        std::string typed;
        for (wchar_t c : amount.text) if (c != L',' && c != L' ' && c < 128) typed += static_cast<char>(c == L'×' ? '*' : c);
        auto v = calc::evaluate(typed);
        auto& a = q.units[static_cast<size_t>(from)];
        auto& b = q.units[static_cast<size_t>(to)];
        rows.group(46 + 64);
        rows.pick("from", L"From", a.name, units(from));
        RectF f = rows.row(64).inset(0, 12);
        ui.edit("amount", f, L"Amount", amount, L"Amount", [this] { invalidate(); });
        rows.group(46 + 64);
        rows.pick("to", L"To", b.name, units(to));
        RectF out = rows.row(64);
        double x = v.value * a.factor + a.offset;
        bool cold = quantity == 2 && x < -1e-9; // below absolute zero
        char buf[40];
        double y = (x - b.offset) / b.factor;
        std::snprintf(buf, sizeof buf, "%.10g", y); // ten digits are more than any of these units deserve
        std::wstring s = !v ? L"–" : cold ? L"Below absolute zero" : pretty(calc::show(std::atof(buf)));
        float size = 28;
        while (size > 13 && Gfx::get().measure(s, { .size = size, .weight = 400, .numeric = true }) > out.w()) size -= 1;
        ui.label(s, out, { .size = size, .weight = 400, .numeric = true }, v && !cold ? t.text : t.dim);
        ui.button("swap", r.takeTop(28).takeLeft(84), "", L"Swap", [this] { std::swap(from, to); invalidate(); }, { .filled = true, .text = 12.5f });
    }

    // ---- Input -------------------------------------------------------------------------

    std::string flashed;             // the key that the keyboard has just used lights up
    Timer flash;
    void light(const std::string& put) { flashed = "key:" + put; flash.start(110, [this] { flashed.clear(); invalidate(); }, false); invalidate(); }
    void onWheel(float n, float, float) override { if (history) scroll.wheel(*this, n * 90); }
    bool onKey(int vk, bool ctrl, bool, bool alt) override {
        if (ctrl && !alt) switch (vk) {
        case '1': setMode("basic"); return true;
        case '2': setMode("scientific"); return true;
        case '3': setMode("programmer"); return true;
        case '4': setMode("convert"); return true;
        case 'H': if (mode != "convert") { history = !history; invalidate(); } return true;
        }
        if (mode == "convert") return false;
        if (ctrl && (vk == 'C' || vk == 'V')) { vk == 'C' ? copy() : paste(); return true; }
        switch (vk) {
        case VK_RETURN: if (ring && !focus.empty()) return false; light("="); equals(); return true;
        case VK_BACK: light("back"); back(); return true;
        case VK_ESCAPE: if (history) { history = false; invalidate(); } else { light("clear"); clear(); } return true;
        case VK_DELETE: light("clear"); clear(); return true;
        case VK_F9: negate(); return true;
        }
        return false;
    }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        if (m == WM_CHAR && mode != "convert" && w > 32 && w < 127) {
            char c = static_cast<char>(w);
            if (c == ',') c = '.';
            if (whole()) { c = static_cast<char>(toupper(c)); if (c == '<' || c == '>') { put(std::string(2, c)); return 0; } if (isdigit(static_cast<unsigned char>(c)) || (c >= 'A' && c <= 'F')) { int d = c <= '9' ? c - '0' : c - 'A' + 10; if (d >= base) { MessageBeep(MB_OK); return 0; } } else if (!strchr("+-*/&|^%~()=", c)) return 0; }
            else if (!isdigit(static_cast<unsigned char>(c)) && !strchr("+-*/^%!().=ep", c)) return 0;
            if (c == '=') { light("="); equals(); return 0; }
            std::string s = c == 'p' && !whole() ? "pi" : std::string(1, c);
            light(s);
            put(s);
            return 0;
        }
        return frame(m, w, l);
    }
    void copy() {
        auto s = widen(done || live().empty() ? expr : live());
        if (s.empty() || !OpenClipboard(hwnd)) return;
        EmptyClipboard();
        if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t))) { memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g); }
        CloseClipboard();
    }
    void paste() {
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(hwnd)) return;
        std::wstring s;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* p = static_cast<const wchar_t*>(GlobalLock(h))) { s.assign(p, wcsnlen(p, 300)); GlobalUnlock(h); }
        CloseClipboard();
        std::string o;
        for (wchar_t c : s) {
            if (c == L'×') o += '*'; else if (c == L'÷') o += '/'; else if (c == L'−' || c == L'–') o += '-'; else if (c == L'π') o += "pi";
            else if (c < 128 && (isalnum(static_cast<int>(c)) || strchr("+-*/^%!().&|~<>", static_cast<char>(c))) && c) o += static_cast<char>(c); // grouping commas and currency signs are left out
        }
        if (o.empty()) return;
        if (done) { expr.clear(); done = false; above.clear(); }
        expr += o;
        error.clear();
        invalidate();
    }
};

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    return runApp(L"Vitrine.Calculator", L"Calculator", line, [] { auto w = std::make_unique<CalculatorWindow>(); w->open(); return w; });
}
