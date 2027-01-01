// Small strict JSON reader/writer. Limits depth and size because it also parses
// widget packages that come from other people.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace vt {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Json>;
    using Member = std::pair<std::string, Json>;

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), num_(b ? 1 : 0) {}
    Json(int n) : type_(Type::Number), num_(n) {}
    Json(int64_t n) : type_(Type::Number), num_(static_cast<double>(n)) {}
    Json(double n) : type_(Type::Number), num_(n) {}
    Json(const char* s) : type_(Type::String), str_(s) {}
    Json(std::string s) : type_(Type::String), str_(std::move(s)) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isString() const { return type_ == Type::String; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isBool() const { return type_ == Type::Bool; }

    bool boolean(bool fallback = false) const { return isBool() ? num_ != 0 : fallback; }
    double number(double fallback = 0) const { return isNumber() ? num_ : fallback; }
    int integer(int fallback = 0) const {
        return isNumber() && num_ >= -2147483648.0 && num_ <= 2147483647.0 ? static_cast<int>(num_) : fallback;
    }
    const std::string& string() const { static const std::string empty; return isString() ? str_ : empty; }
    std::string string(const std::string& fallback) const { return isString() ? str_ : fallback; }

    const Array& items() const { return arr_; }
    Array& items() { return arr_; }
    const std::vector<Member>& members() const { return obj_; }
    size_t size() const { return isObject() ? obj_.size() : arr_.size(); }

    bool has(std::string_view key) const { return find(key) != nullptr; }
    const Json* find(std::string_view key) const {
        for (auto& m : obj_) if (m.first == key) return &m.second;
        return nullptr;
    }
    const Json& operator[](std::string_view key) const {
        static const Json null;
        auto* j = find(key);
        return j ? *j : null;
    }
    Json& set(const std::string& key, Json value) {
        if (type_ == Type::Null) type_ = Type::Object;
        for (auto& m : obj_) if (m.first == key) { m.second = std::move(value); return *this; }
        obj_.emplace_back(key, std::move(value));
        return *this;
    }
    Json& push(Json value) {
        if (type_ == Type::Null) type_ = Type::Array;
        arr_.push_back(std::move(value));
        return *this;
    }

    static Json parse(std::string_view text, int maxDepth = 32) {
        if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
        Parser p{ text, 0, maxDepth };
        Json j = p.value(0);
        p.space();
        if (p.pos != text.size()) p.fail("unexpected text after the document");
        return j;
    }
    std::string dump(int indent = 2) const { std::string out; write(out, indent, 0); return out; }

private:
    struct Parser {
        std::string_view s;
        size_t pos;
        int maxDepth;

        [[noreturn]] void fail(const char* why) const {
            size_t line = 1;
            for (size_t i = 0; i < pos && i < s.size(); ++i) line += s[i] == '\n';
            throw std::runtime_error("JSON line " + std::to_string(line) + ": " + why);
        }
        void space() { while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos; }
        bool eat(char c) { space(); if (pos < s.size() && s[pos] == c) { ++pos; return true; } return false; }
        bool word(std::string_view w) { if (s.substr(pos, w.size()) == w) { pos += w.size(); return true; } return false; }

        Json value(int depth) {
            if (depth > maxDepth) fail("nested too deeply");
            space();
            if (pos >= s.size()) fail("unexpected end");
            char c = s[pos];
            if (c == '{') {
                ++pos;
                Json j = object();
                if (eat('}')) return j;
                do {
                    space();
                    if (pos >= s.size() || s[pos] != '"') fail("expected a member name");
                    std::string key = text();
                    if (!eat(':')) fail("expected ':'");
                    if (j.find(key)) fail("duplicate member name");
                    j.obj_.emplace_back(std::move(key), value(depth + 1));
                } while (eat(','));
                if (!eat('}')) fail("expected ',' or '}'");
                return j;
            }
            if (c == '[') {
                ++pos;
                Json j = array();
                if (eat(']')) return j;
                do j.arr_.push_back(value(depth + 1)); while (eat(','));
                if (!eat(']')) fail("expected ',' or ']'");
                return j;
            }
            if (c == '"') return Json(text());
            if (word("true")) return Json(true);
            if (word("false")) return Json(false);
            if (word("null")) return Json();
            return number();
        }
        Json number() {
            size_t b = pos;
            auto digits = [&] { size_t d = pos; while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos; return pos > d; };
            if (pos < s.size() && s[pos] == '-') ++pos;
            if (!digits()) fail("unexpected character");
            if (pos < s.size() && s[pos] == '.') { ++pos; if (!digits()) fail("bad number"); }
            if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
                ++pos;
                if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                if (!digits()) fail("bad number");
            }
            double d = std::strtod(std::string(s.substr(b, pos - b)).c_str(), nullptr);
            if (!std::isfinite(d)) fail("number out of range");
            return Json(d);
        }
        unsigned hex4() {
            unsigned v = 0;
            for (int i = 0; i < 4; ++i, ++pos) {
                char h = pos < s.size() ? s[pos] : 0;
                v <<= 4;
                if (h >= '0' && h <= '9') v |= h - '0';
                else if (h >= 'a' && h <= 'f') v |= h - 'a' + 10;
                else if (h >= 'A' && h <= 'F') v |= h - 'A' + 10;
                else fail("bad \\u escape");
            }
            return v;
        }
        std::string text() {
            ++pos;
            std::string out;
            while (true) {
                if (pos >= s.size()) fail("unterminated string");
                char c = s[pos++];
                if (c == '"') return out;
                if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
                if (c != '\\') { out += c; continue; }
                char e = pos < s.size() ? s[pos++] : 0;
                switch (e) {
                case '"': case '\\': case '/': out += e; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        if (!word("\\u")) fail("lone surrogate");
                        unsigned lo = hex4();
                        if (lo < 0xDC00 || lo > 0xDFFF) fail("lone surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp < 0xE000) fail("lone surrogate");
                    if (cp < 0x80) out += static_cast<char>(cp);
                    else if (cp < 0x800) { out += static_cast<char>(0xC0 | cp >> 6); out += static_cast<char>(0x80 | (cp & 63)); }
                    else if (cp < 0x10000) { out += static_cast<char>(0xE0 | cp >> 12); out += static_cast<char>(0x80 | (cp >> 6 & 63)); out += static_cast<char>(0x80 | (cp & 63)); }
                    else { out += static_cast<char>(0xF0 | cp >> 18); out += static_cast<char>(0x80 | (cp >> 12 & 63)); out += static_cast<char>(0x80 | (cp >> 6 & 63)); out += static_cast<char>(0x80 | (cp & 63)); }
                    break;
                }
                default: fail("bad escape");
                }
            }
        }
    };

    static void quote(std::string& out, const std::string& s) {
        out += '"';
        for (char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out += c;
            }
        }
        out += '"';
    }
    void write(std::string& out, int indent, int level) const {
        auto line = [&](int l) { if (indent) { out += '\n'; out.append(static_cast<size_t>(indent) * l, ' '); } };
        switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += num_ != 0 ? "true" : "false"; break;
        case Type::Number: {
            char b[32];
            if (num_ == std::floor(num_) && std::fabs(num_) < 1e15) std::snprintf(b, sizeof b, "%.0f", num_);
            else std::snprintf(b, sizeof b, "%.10g", num_);
            out += b;
            break;
        }
        case Type::String: quote(out, str_); break;
        case Type::Array:
            out += '[';
            for (size_t i = 0; i < arr_.size(); ++i) { if (i) out += ','; line(level + 1); arr_[i].write(out, indent, level + 1); }
            if (!arr_.empty()) line(level);
            out += ']';
            break;
        case Type::Object:
            out += '{';
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) out += ',';
                line(level + 1);
                quote(out, obj_[i].first);
                out += indent ? ": " : ":";
                obj_[i].second.write(out, indent, level + 1);
            }
            if (!obj_.empty()) line(level);
            out += '}';
            break;
        }
    }

    Type type_ = Type::Null;
    double num_ = 0;
    std::string str_;
    Array arr_;
    std::vector<Member> obj_;
};

} // namespace vt
