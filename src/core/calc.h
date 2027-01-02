// The calculator's arithmetic. Expressions are text such as "200+10%" or "sin(30)^2".
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace vt::calc {

struct Result { double value = 0; std::string error; explicit operator bool() const { return error.empty(); } };

// Fifteen digits are shown, which hides the noise of binary fractions: 0.1+0.2 is 0.3.
inline std::string show(double v) {
    if (std::isnan(v)) return "Not a number";
    if (std::isinf(v)) return v > 0 ? "\xE2\x88\x9E" : "-\xE2\x88\x9E";
    if (v == 0) return "0";
    char b[64];
    double a = std::fabs(v);
    if (a >= 1e15 || a < 1e-9) {
        std::snprintf(b, sizeof b, "%.14e", v);
        std::string s = b, m = s.substr(0, s.find('e')), x = s.substr(s.find('e') + 1);
        while (m.back() == '0') m.pop_back();
        if (m.back() == '.') m.pop_back();
        return m + "e" + std::to_string(std::stoi(x));
    }
    std::snprintf(b, sizeof b, "%.*f", std::max(0, 14 - static_cast<int>(std::floor(std::log10(a)))), v);
    std::string s = b;
    if (s.find('.') != std::string::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
    return s == "-0" ? "0" : s;
}

class Real {
public:
    Real(std::string_view s, bool degrees, double answer) : s_(s), degrees_(degrees), ans_(answer) {}
    Result run() {
        double v = sum();
        skip();
        if (error_.empty() && at_ < s_.size()) fail("This can\xE2\x80\x99t be worked out");
        if (error_.empty() && std::isnan(v)) fail("Not a number");
        if (error_.empty() && std::isinf(v)) fail("Too large");
        return { v, error_ };
    }
private:
    void fail(const char* e) { if (error_.empty()) error_ = e; }
    void skip() { while (at_ < s_.size() && s_[at_] == ' ') ++at_; }
    bool take(std::string_view t) { skip(); if (s_.substr(at_, t.size()) != t) return false; at_ += t.size(); return true; }
    char peek() { skip(); return at_ < s_.size() ? s_[at_] : 0; }
    // 200+10% adds ten percent of 200. 200*10% is 20.
    double sum() {
        double v = product();
        while (error_.empty()) {
            int sign = take("+") ? 1 : take("-") ? -1 : 0;
            if (!sign) break;
            percent_ = false;
            double r = product();
            v += sign * (percent_ ? v * r : r);
            percent_ = false;
        }
        return v;
    }
    double product() {
        double v = unary();
        while (error_.empty()) {
            if (take("*")) { v *= unary(); percent_ = false; }
            else if (take("/")) { double d = unary(); percent_ = false; if (d == 0) fail("Can\xE2\x80\x99t divide by zero"); v /= d; }
            else if (take("mod")) { double d = unary(); percent_ = false; if (d == 0) fail("Can\xE2\x80\x99t divide by zero"); v = v - d * std::floor(v / d); }
            else if (char c = peek(); c == '(' || std::isalpha(static_cast<unsigned char>(c))) { v *= power(); percent_ = false; } // 2(3+4), 2pi
            else break;
        }
        return v;
    }
    double unary() {
        if (take("-")) return -unary();
        if (take("+")) return unary();
        return power();
    }
    double power() {
        double v = postfix();
        if (take("^")) { double p = unary(); percent_ = false; v = v < 0 && std::fabs(p) < 1 && p != 0 && std::fmod(std::round(1 / p), 2) != 0 && std::fabs(1 / p - std::round(1 / p)) < 1e-12 ? -std::pow(-v, p) : std::pow(v, p); } // odd roots of negative numbers
        return v;
    }
    double postfix() {
        double v = atom();
        while (error_.empty()) {
            if (take("!")) { if (v < 0 || v != std::floor(v) || v > 170) fail(v > 170 ? "Too large" : "Factorials need a whole number"); else v = std::round(std::tgamma(v + 1)); }
            else if (take("%")) { v /= 100; percent_ = true; }
            else break;
        }
        return v;
    }
    double atom() {
        if (++depth_ > 200) { fail("Too many brackets"); return 0; }
        struct Up { int& d; ~Up() { --d; } } up{ depth_ };
        char c = peek();
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            size_t from = at_;
            while (at_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[at_])) || s_[at_] == '.')) ++at_;
            if (at_ + 1 < s_.size() && s_[at_] == 'e' && (std::isdigit(static_cast<unsigned char>(s_[at_ + 1])) || ((s_[at_ + 1] == '-' || s_[at_ + 1] == '+') && at_ + 2 < s_.size() && std::isdigit(static_cast<unsigned char>(s_[at_ + 2]))))) {
                at_ += 2;
                while (at_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[at_]))) ++at_;
            }
            std::string n(s_.substr(from, at_ - from));
            if (n == "." || n.find('.') != n.rfind('.')) { fail("That number is not complete"); return 0; }
            try { return std::stod(n); } catch (...) { fail("Too large"); return 0; }
        }
        if (take("(")) { double v = sum(); percent_ = false; if (!take(")")) { skip(); if (at_ < s_.size()) fail("A bracket is missing"); } return v; } // one left open at the end is fine
        if (std::isalpha(static_cast<unsigned char>(c))) {
            size_t from = at_;
            while (at_ < s_.size() && std::isalpha(static_cast<unsigned char>(s_[at_]))) ++at_;
            auto f = s_.substr(from, at_ - from);
            if (f == "pi") return kPi;
            if (f == "e") return 2.718281828459045;
            if (f == "Ans") return ans_;
            if (peek() != '(') { fail("This can\xE2\x80\x99t be worked out"); return 0; }
            double x = atom(), k = degrees_ ? kPi / 180 : 1;
            auto turn = [&](double v) { return std::fabs(v - std::round(v)) < 1e-15 ? std::round(v) : v; }; // sin(180°) is 0
            if (f == "sin") return turn(std::sin(x * k));
            if (f == "cos") return turn(std::cos(x * k));
            if (f == "tan") { if (std::fabs(std::cos(x * k)) < 1e-15) fail("Not defined here"); return turn(std::tan(x * k)); }
            if (f == "asin") return std::asin(x) / k;
            if (f == "acos") return std::acos(x) / k;
            if (f == "atan") return std::atan(x) / k;
            if (f == "sinh") return std::sinh(x);
            if (f == "cosh") return std::cosh(x);
            if (f == "tanh") return std::tanh(x);
            if (f == "ln" || f == "log") { if (x <= 0) { fail("Logarithms need a number above zero"); return 0; } return f == "ln" ? std::log(x) : std::log10(x); }
            if (f == "sqrt") { if (x < 0) fail("No root of a negative number"); return std::sqrt(x); }
            if (f == "cbrt") return std::cbrt(x);
            if (f == "abs") return std::fabs(x);
            if (f == "exp") return std::exp(x);
            fail("This can\xE2\x80\x99t be worked out");
            return 0;
        }
        fail(c ? "This can\xE2\x80\x99t be worked out" : "Something is missing at the end");
        return 0;
    }
    static constexpr double kPi = 3.141592653589793;
    std::string_view s_;
    size_t at_ = 0;
    int depth_ = 0;
    bool degrees_, percent_ = false;
    double ans_;
    std::string error_;
};
inline Result evaluate(std::string_view s, bool degrees = true, double answer = 0) { return Real(s, degrees, answer).run(); }

// ---- Whole numbers for programmers: 64 bits, wrapping around as processors do ------------

struct Whole { int64_t value = 0; std::string error; explicit operator bool() const { return error.empty(); } };

class Bits {
public:
    Bits(std::string_view s, int base) : s_(s), base_(base) {}
    Whole run() { auto v = any(0); if (error_.empty() && at_ < s_.size()) fail("This can\xE2\x80\x99t be worked out"); return { static_cast<int64_t>(v), error_ }; }
private:
    void fail(const char* e) { if (error_.empty()) error_ = e; }
    bool take(std::string_view t) { while (at_ < s_.size() && s_[at_] == ' ') ++at_; if (s_.substr(at_, t.size()) != t) return false; at_ += t.size(); return true; }
    uint64_t any(int level) { // or, xor, and, shifts, sums, products
        if (level == 6) return unary();
        uint64_t v = any(level + 1);
        while (error_.empty()) {
            if (level == 0 && take("|")) v |= any(1);
            else if (level == 1 && take("^")) v ^= any(2);
            else if (level == 2 && take("&")) v &= any(3);
            else if (level == 3 && take("<<")) { auto n = any(4); v = n > 63 ? 0 : v << n; }
            else if (level == 3 && take(">>")) { auto n = any(4); v = static_cast<uint64_t>(static_cast<int64_t>(v) >> (n > 63 ? 63 : n)); }
            else if (level == 4 && take("+")) v += any(5);
            else if (level == 4 && take("-")) v -= any(5);
            else if (level == 5 && take("*")) v *= any(6);
            else if (level == 5 && (take("/") || take("%"))) {
                bool rest = s_[at_ - 1] == '%';
                auto d = static_cast<int64_t>(any(6)), n = static_cast<int64_t>(v);
                if (!d) { if (error_.empty()) fail("Can\xE2\x80\x99t divide by zero"); return 0; }
                v = d == -1 ? (rest ? 0 : 0 - v) : static_cast<uint64_t>(rest ? n % d : n / d);
            } else break;
        }
        return v;
    }
    uint64_t unary() {
        if (++depth_ > 200) { fail("Too many brackets"); return 0; }
        struct Up { int& d; ~Up() { --d; } } up{ depth_ };
        if (take("-")) return 0 - unary();
        if (take("~")) return ~unary();
        if (take("(")) { auto v = any(0); if (!take(")") && at_ < s_.size()) fail("A bracket is missing"); return v; }
        uint64_t v = 0;
        size_t from = at_;
        for (; at_ < s_.size(); ++at_) {
            char c = s_[at_];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
            if (d >= base_) break;
            if (v > (~0ull - static_cast<unsigned>(d)) / static_cast<unsigned>(base_)) { fail("Larger than 64 bits"); return 0; }
            v = v * static_cast<unsigned>(base_) + static_cast<unsigned>(d);
        }
        if (at_ == from) fail("Something is missing");
        return v;
    }
    std::string_view s_;
    size_t at_ = 0;
    int base_, depth_ = 0;
    std::string error_;
};
inline Whole evaluateBits(std::string_view s, int base) { return Bits(s, base).run(); }
inline std::string showBits(int64_t v, int base) {
    if (base == 10) return std::to_string(v);
    auto u = static_cast<uint64_t>(v);
    std::string o;
    do { o.insert(o.begin(), "0123456789ABCDEF"[u % static_cast<unsigned>(base)]); u /= static_cast<unsigned>(base); } while (u);
    return o;
}

} // namespace vt::calc
