// The text editor's document: text, line index, undo, search and file encodings. No Windows here,
// so that it can be tested anywhere.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vt::text {

using Str = std::u16string;
using View = std::u16string_view;
inline bool high(char16_t c) { return (c & 0xFC00) == 0xD800; }
inline bool low(char16_t c) { return (c & 0xFC00) == 0xDC00; }
inline char16_t fold(char16_t c) { // simple case folding for the scripts that have it in the common ranges
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? static_cast<char16_t>(c + 32) : c;
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F)) return static_cast<char16_t>(c + 32);
    if (c >= 0x400 && c <= 0x40F) return static_cast<char16_t>(c + 80);
    if (c >= 0x100 && c <= 0x17F && c != 0x130 && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x178 && c != 0x17F) {
        bool odd = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E); // capitals are odd here, even elsewhere
        return odd ? static_cast<char16_t>(c + (c & 1)) : static_cast<char16_t>(c | 1);
    }
    return c;
}
inline bool wordChar(char16_t c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && !(c >= 0x2000 && c <= 0x206F) && !(c >= 0x3000 && c <= 0x303F)); }

// ---- Encodings ---------------------------------------------------------------------------

enum class Encoding { Utf8, Utf8Bom, Utf16le, Utf16be, Ansi };
enum class Ending { Crlf, Lf, Cr, Mixed }; // Mixed keeps every carriage return in the text, so nothing is changed on saving

inline bool decodeUtf8(std::string_view s, Str& out) { // false when it is not valid UTF-8
    out.clear();
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        auto b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) { out += static_cast<char16_t>(b); ++i; continue; }
        int n = b >= 0xC2 && b < 0xE0 ? 1 : b >= 0xE0 && b < 0xF0 ? 2 : b >= 0xF0 && b < 0xF5 ? 3 : 0;
        if (!n || i + n >= s.size()) return false;
        uint32_t c = b & (0x3F >> n);
        for (int k = 1; k <= n; ++k) { auto t = static_cast<unsigned char>(s[i + k]); if ((t & 0xC0) != 0x80) return false; c = c << 6 | (t & 0x3F); }
        if ((n == 2 && (c < 0x800 || (c >= 0xD800 && c < 0xE000))) || (n == 3 && (c < 0x10000 || c > 0x10FFFF))) return false;
        if (c < 0x10000) out += static_cast<char16_t>(c);
        else { c -= 0x10000; out += static_cast<char16_t>(0xD800 + (c >> 10)); out += static_cast<char16_t>(0xDC00 + (c & 0x3FF)); }
        i += n + 1;
    }
    return true;
}
inline std::string encodeUtf8(View s) {
    std::string o;
    o.reserve(s.size() + s.size() / 8);
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t c = s[i];
        if (high(s[i]) && i + 1 < s.size() && low(s[i + 1])) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        else if (high(s[i]) || low(s[i])) c = 0xFFFD;
        if (c < 0x80) o += static_cast<char>(c);
        else if (c < 0x800) { o += static_cast<char>(0xC0 | c >> 6); o += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += static_cast<char>(0xE0 | c >> 12); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
        else { o += static_cast<char>(0xF0 | c >> 18); o += static_cast<char>(0x80 | (c >> 12 & 63)); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
    }
    return o;
}

// Reads the bytes of a file. Returns false for text that is neither Unicode nor UTF-8: the caller
// then converts from the PC's own code page and calls it Ansi.
inline bool decode(std::string_view b, Str& out, Encoding& e) {
    auto u = [&](size_t i) { return static_cast<unsigned char>(b[i]); };
    auto wide = [&](size_t from, bool big) {
        out.clear();
        out.reserve(b.size() / 2);
        for (size_t i = from; i + 1 < b.size(); i += 2) out += static_cast<char16_t>(big ? u(i) << 8 | u(i + 1) : u(i + 1) << 8 | u(i));
        return b.size() % 2 == 0; // half a character at the end would be lost
    };
    if (b.size() >= 2 && u(0) == 0xFF && u(1) == 0xFE) { e = Encoding::Utf16le; return wide(2, false); }
    if (b.size() >= 2 && u(0) == 0xFE && u(1) == 0xFF) { e = Encoding::Utf16be; return wide(2, true); }
    if (b.size() >= 3 && u(0) == 0xEF && u(1) == 0xBB && u(2) == 0xBF) { e = Encoding::Utf8Bom; return decodeUtf8(b.substr(3), out); }
    e = Encoding::Utf8;
    return decodeUtf8(b, out);
}
inline std::string encode(View s, Encoding e) { // not for Ansi
    if (e == Encoding::Utf8) return encodeUtf8(s);
    if (e == Encoding::Utf8Bom) return "\xEF\xBB\xBF" + encodeUtf8(s);
    bool big = e == Encoding::Utf16be;
    std::string o = big ? "\xFE\xFF" : "\xFF\xFE";
    o.reserve(s.size() * 2 + 2);
    for (char16_t c : s) { char hi = static_cast<char>(c >> 8), lo = static_cast<char>(c & 255); o += big ? hi : lo; o += big ? lo : hi; }
    return o;
}

// In memory every line ends with \n. This finds out how the file had it.
inline Ending unifyEndings(Str& s) {
    size_t crlf = 0, lf = 0, cr = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') ++lf;
        else if (s[i] == '\r') { if (i + 1 < s.size() && s[i + 1] == '\n') { ++crlf; ++i; } else ++cr; }
    }
    if ((crlf > 0) + (lf > 0) + (cr > 0) > 1) return Ending::Mixed;
    if (crlf) { size_t o = 0; for (char16_t c : s) if (c != '\r') s[o++] = c; s.resize(o); return Ending::Crlf; }
    if (cr) { std::replace(s.begin(), s.end(), u'\r', u'\n'); return Ending::Cr; }
    return lf ? Ending::Lf : Ending::Crlf; // one line: Windows' own ending for lines still to come
}
inline Str applyEndings(View s, Ending e) {
    if (e == Ending::Lf || e == Ending::Mixed) return Str(s);
    Str o;
    o.reserve(s.size() + s.size() / 20);
    for (char16_t c : s) { if (c == '\n') { o += u'\r'; if (e == Ending::Crlf) o += u'\n'; } else o += c; }
    return o;
}

// ---- Document ----------------------------------------------------------------------------

class Document {
public:
    static constexpr size_t kLongest = 4000; // longer lines are shown in pieces, so that drawing stays quick

    const Str& text() const { return text_; }
    size_t size() const { return text_.size(); }
    void load(Str s) { text_ = std::move(s); rows_ = { { 0, true } }; soft_ = 0; bytes_ = 0; ++revision_; index(0, text_.size(), 0); undo_.clear(); redo_.clear(); saved_ = 0; stamp_ = 0; joined_ = false; }

    // Rows are lines, or pieces of a very long line.
    size_t rows() const { return rows_.size(); }
    size_t rowStart(size_t r) const { return rows_[r].at; }
    bool rowIsLine(size_t r) const { return rows_[r].line; }
    size_t rowEnd(size_t r) const { size_t e = r + 1 < rows_.size() ? rows_[r + 1].at : text_.size(); return r + 1 < rows_.size() && rows_[r + 1].line ? e - 1 : e; }
    View row(size_t r) const { return View(text_).substr(rows_[r].at, rowEnd(r) - rows_[r].at); }
    size_t rowOf(size_t pos) const { return static_cast<size_t>(std::upper_bound(rows_.begin(), rows_.end(), pos, [](size_t p, const Row& r) { return p < r.at; }) - rows_.begin()) - 1; }
    size_t lineNumber(size_t row) const { return soft_ ? static_cast<size_t>(std::count_if(rows_.begin(), rows_.begin() + static_cast<std::ptrdiff_t>(row) + 1, [](auto& r) { return r.line; })) : row + 1; }
    size_t lines() const { return rows_.size() - soft_; }
    size_t rowOfLine(size_t line) const { // from 1
        if (!soft_) return std::clamp<size_t>(line, 1, rows_.size()) - 1;
        size_t n = 0, last = 0;
        for (size_t i = 0; i < rows_.size(); ++i) if (rows_[i].line) { last = i; if (++n == line) break; }
        return last;
    }

    // Every change goes through here. Typing in one go is undone in one go.
    void replace(size_t from, size_t to, View s, bool typing = false) {
        if (from == to && s.empty()) return;
        Edit e{ from, Str(View(text_).substr(from, to - from)), Str(s), ++next_ };
        bool joins = typing && joined_ && !undo_.empty() && undo_.back().stamp == stamp_ && stamp_ != saved_ && from == to && undo_.back().removed.empty() && undo_.back().at + undo_.back().added.size() == from && s != u"\n" && !(s == u" " && undo_.back().added.back() != ' ');
        apply(from, to, s);
        redo_.clear();
        if (joins) { undo_.back().added += s; stamp_ = undo_.back().stamp = e.stamp; }
        else { stamp_ = e.stamp; bytes_ += (e.removed.size() + e.added.size()) * 2; undo_.push_back(std::move(e)); trim(); }
        joined_ = typing && s != u"\n";
    }
    void breakTyping() { joined_ = false; }
    // Several changes that are undone together.
    void replaceAll(const std::vector<std::pair<size_t, size_t>>& ranges, View s) { // sorted, apart from each other
        if (ranges.empty()) return;
        Str out;
        size_t from = ranges.front().first, to = ranges.back().second, at = from;
        for (auto& [a, b] : ranges) { out.append(text_, at, a - at); out += s; at = b; }
        replace(from, to, out);
    }
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // Gives the range to select afterwards.
    bool undo(size_t& a, size_t& b) {
        if (undo_.empty()) return false;
        Edit e = std::move(undo_.back());
        undo_.pop_back();
        apply(e.at, e.at + e.added.size(), e.removed);
        a = e.at; b = e.at + e.removed.size();
        redo_.push_back(std::move(e));
        stamp_ = undo_.empty() ? 0 : undo_.back().stamp;
        joined_ = false;
        return true;
    }
    bool redo(size_t& a, size_t& b) {
        if (redo_.empty()) return false;
        Edit e = std::move(redo_.back());
        redo_.pop_back();
        apply(e.at, e.at + e.removed.size(), e.added);
        a = b = e.at + e.added.size();
        stamp_ = e.stamp;
        undo_.push_back(std::move(e));
        joined_ = false;
        return true;
    }
    bool dirty() const { return stamp_ != saved_; }
    void markSaved() { saved_ = stamp_; joined_ = false; }
    void markDirty() { saved_ = ~0ull; }
    uint64_t revision() const { return revision_; } // another number after every change

    size_t step(size_t p, int dir) const { // one character, and never into the middle of a pair
        if (dir < 0) { if (!p) return 0; --p; if (p && low(text_[p]) && high(text_[p - 1])) --p; return p; }
        if (p >= text_.size()) return text_.size();
        return p + (high(text_[p]) && p + 1 < text_.size() && low(text_[p + 1]) ? 2 : 1);
    }
    size_t word(size_t p, int dir) const {
        auto space = [&](size_t i) { return text_[i] == ' ' || text_[i] == '\t'; };
        size_t n = text_.size();
        if (dir < 0) {
            while (p && space(p - 1)) --p;
            if (!p) return 0;
            if (text_[p - 1] == '\n') return p - 1;
            bool w = wordChar(text_[p - 1]);
            while (p && !space(p - 1) && text_[p - 1] != '\n' && wordChar(text_[p - 1]) == w) --p;
            return p;
        }
        if (p >= n) return n;
        if (text_[p] == '\n') return p + 1;
        bool w = wordChar(text_[p]);
        if (!space(p)) while (p < n && !space(p) && text_[p] != '\n' && wordChar(text_[p]) == w) ++p;
        while (p < n && space(p)) ++p;
        return p;
    }
    std::pair<size_t, size_t> wordAt(size_t p) const {
        size_t n = text_.size(), a = p, b = p;
        if (p < n && !wordChar(text_[p]) && p && wordChar(text_[p - 1])) --p;
        if (p >= n || !wordChar(text_[p])) { if (p >= n && p && wordChar(text_[p - 1])) --p; else return { a, p < n && text_[p] != '\n' ? step(p, 1) : p }; }
        a = b = p;
        while (a && wordChar(text_[a - 1])) --a;
        while (b < n && wordChar(text_[b])) ++b;
        return { a, b };
    }

private:
    struct Row { size_t at; bool line; };
    struct Edit { size_t at; Str removed, added; uint64_t stamp; };

    // Finds the rows of text_[from, to), where `from` starts row r, and puts them after row r.
    void index(size_t from, size_t to, size_t r) {
        std::vector<Row> add;
        size_t start = from;
        for (size_t i = from; i < to; ++i) {
            if (text_[i] == '\n') { add.push_back({ i + 1, true }); start = i + 1; }
            else if (i - start >= kLongest && !low(text_[i])) { add.push_back({ i, false }); start = i; ++soft_; }
        }
        rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(r) + 1, add.begin(), add.end());
    }
    void apply(size_t from, size_t to, View s) {
        // Whole lines around the change are read again. Everything after them only moves.
        size_t first = rowOf(from), last = rowOf(to);
        while (!rows_[first].line) --first;
        ++last;
        while (last < rows_.size() && !rows_[last].line) ++last;
        size_t start = rows_[first].at;
        bool tail = last < rows_.size();
        size_t end = tail ? rows_[last].at : text_.size();
        for (size_t i = first + 1; i < last; ++i) soft_ -= !rows_[i].line;
        text_.replace(from, to - from, s);
        auto shift = s.size() - (to - from); // may wrap around, and then it does so for every sum
        for (size_t i = last; i < rows_.size(); ++i) rows_[i].at += shift;
        rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(first) + 1, rows_.begin() + static_cast<std::ptrdiff_t>(last));
        end += shift;
        index(start, tail ? end - 1 : end, first); // the last \n belongs to the row that is there already
        ++revision_;
    }
    void trim() { while (bytes_ > (256u << 20) && undo_.size() > 1) { bytes_ -= std::min(bytes_, (undo_.front().removed.size() + undo_.front().added.size()) * 2); undo_.erase(undo_.begin()); } }

    Str text_;
    std::vector<Row> rows_ = { { 0, true } };
    size_t soft_ = 0;
    std::vector<Edit> undo_, redo_;
    size_t bytes_ = 0;
    uint64_t next_ = 0, stamp_ = 0, saved_ = 0, revision_ = 0;
    bool joined_ = false;
};

// ---- Search ------------------------------------------------------------------------------

struct Find { Str what; bool matchCase = false, wholeWord = false; };

inline std::vector<std::pair<size_t, size_t>> findAll(const Str& in, const Find& f, size_t limit = 1000000) {
    std::vector<std::pair<size_t, size_t>> out;
    size_t n = f.what.size();
    if (!n || n > in.size()) return out;
    Str want = f.what;
    if (!f.matchCase) for (auto& c : want) c = fold(c);
    auto same = [&](size_t i) { for (size_t k = 1; k < n; ++k) if ((f.matchCase ? in[i + k] : fold(in[i + k])) != want[k]) return false; return true; };
    for (size_t i = 0; i + n <= in.size();) {
        if ((f.matchCase ? in[i] : fold(in[i])) == want[0] && same(i) &&
            (!f.wholeWord || ((!i || !wordChar(in[i - 1]) || !wordChar(in[i])) && (i + n == in.size() || !wordChar(in[i + n]) || !wordChar(in[i + n - 1]))))) {
            out.push_back({ i, i + n });
            if (out.size() >= limit) break;
            i += n;
        } else ++i;
    }
    return out;
}

} // namespace vt::text
