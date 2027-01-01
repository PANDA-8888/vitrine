#include "widget.h"
#include "../../third_party/miniz/miniz.h"
#include <algorithm>
#include <cstring>

namespace vt::widget {

namespace {

[[noreturn]] void bad(const std::string& why) { throw std::runtime_error(why); }

const std::map<std::string, NodeType> kTypes = {
    { "column", NodeType::Column }, { "row", NodeType::Row }, { "stack", NodeType::Stack }, { "text", NodeType::Text },
    { "icon", NodeType::Icon }, { "image", NodeType::Image }, { "progress", NodeType::Progress }, { "ring", NodeType::Ring },
    { "graph", NodeType::Graph }, { "button", NodeType::Button }, { "spacer", NodeType::Spacer }, { "divider", NodeType::Divider },
};

const std::set<std::string> kFilters = { "percent", "round", "bytes", "upper", "duration" };

bool safePath(const std::string& p) {
    if (p.empty() || p.size() > 120 || p.front() == '/' || p.back() == '/') return false;
    std::string part;
    auto ok = [&] {
        if (part.empty() || part.front() == '.' || part.back() == '.') return false;
        std::string stem = part.substr(0, part.find('.'));
        std::transform(stem.begin(), stem.end(), stem.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
        static const std::set<std::string> reserved = { "con", "prn", "aux", "nul" };
        bool port = stem.size() == 4 && (stem.substr(0, 3) == "com" || stem.substr(0, 3) == "lpt") && stem[3] >= '0' && stem[3] <= '9';
        return !reserved.count(stem) && !port;
    };
    for (char c : p) {
        if (c == '/') { if (!ok()) return false; part.clear(); continue; }
        bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!plain) return false;
        part += c;
    }
    return ok();
}

bool endsWith(const std::string& s, const char* e) {
    size_t n = std::strlen(e);
    return s.size() >= n && s.compare(s.size() - n, n, e) == 0;
}

bool identifier(const std::string& s, bool dots) {
    if (s.empty() || s.size() > 80 || s.front() == '.' || s.back() == '.' || s.find("..") != std::string::npos) return false;
    return std::all_of(s.begin(), s.end(), [&](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || (dots && c == '.');
    });
}

struct Validator {
    const Files& files;
    Manifest m;
    int nodes = 0;

    void onlyKeys(const Json& j, std::initializer_list<const char*> keys, const std::string& where) {
        if (!j.isObject()) bad(where + " must be an object.");
        for (auto& [k, v] : j.members())
            if (std::none_of(keys.begin(), keys.end(), [&, &name = k](const char* x) { return name == x; }))
                bad(where + " has an unknown property \"" + k + "\".");
    }
    std::string str(const Json& j, const char* key, size_t limit, bool required, const std::string& where) {
        auto* v = j.find(key);
        if (!v) { if (required) bad(where + " needs \"" + key + "\"."); return {}; }
        if (!v->isString() || v->string().size() > limit || (required && v->string().empty()))
            bad(where + ": \"" + key + "\" must be text of at most " + std::to_string(limit) + " characters.");
        return v->string();
    }
    double num(const Json& j, const char* key, double fallback, double lo, double hi, const std::string& where) {
        auto* v = j.find(key);
        if (!v) return fallback;
        if (!v->isNumber() || v->number() < lo || v->number() > hi)
            bad(where + ": \"" + key + "\" must be a number from " + Json(lo).dump(0) + " to " + Json(hi).dump(0) + ".");
        return v->number();
    }
    bool boolean(const Json& j, const char* key, const std::string& where) {
        auto* v = j.find(key);
        if (v && !v->isBool()) bad(where + ": \"" + key + "\" must be true or false.");
        return v && v->boolean();
    }
    void path(const std::string& p, const std::string& where) {
        size_t dot = p.find('.');
        std::string head = p.substr(0, dot), field = dot == std::string::npos ? "" : p.substr(dot + 1);
        if (head == "settings") {
            if (std::none_of(m.settings.begin(), m.settings.end(), [&](auto& s) { return s.id == field; }))
                bad(where + " uses the setting \"" + field + "\", which the manifest does not define.");
            return;
        }
        auto it = providers().find(head);
        if (it == providers().end() || !it->second.count(field)) bad(where + " uses unknown data \"" + p + "\".");
        if (!m.data.count(head)) bad(where + " uses \"" + head + "\" data, which the manifest does not list under \"data\".");
    }
    Binding binding(const std::string& s, const std::string& where) {
        Binding b{ s, false };
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '}') bad(where + " has an unmatched \"}\".");
            if (s[i] != '{') continue;
            size_t e = s.find('}', i);
            if (e == std::string::npos) bad(where + " has an unmatched \"{\".");
            std::string inner = s.substr(i + 1, e - i - 1);
            size_t bar = inner.find('|');
            if (bar != std::string::npos && !kFilters.count(inner.substr(bar + 1))) bad(where + " uses an unknown filter.");
            path(inner.substr(0, bar), where);
            b.dynamic = true;
            i = e;
        }
        return b;
    }
    void checkColor(const std::string& c, const std::string& where) {
        static const std::set<std::string> tokens = { "text", "dim", "accent", "good", "warn", "bad" };
        if (tokens.count(c)) return;
        if (c.size() == 7 && c[0] == '#' && c.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) return;
        bad(where + ": \"" + c + "\" is not a color name or #RRGGBB.");
    }
    void checkAction(const std::string& a, const std::string& where) {
        static const std::map<std::string, std::string> plain = {
            { "media.toggle", "media" }, { "media.next", "media" }, { "media.previous", "media" },
            { "timer.toggle", "timer" }, { "timer.reset", "timer" },
        };
        if (auto it = plain.find(a); it != plain.end()) {
            if (!m.data.count(it->second)) bad(where + " needs \"" + it->second + "\" under \"data\".");
            return;
        }
        if (a.rfind("timer.start:", 0) == 0) {
            if (!m.data.count("timer")) bad(where + " needs \"timer\" under \"data\".");
            std::string n = a.substr(12);
            if (!n.empty() && n.size() <= 5 && n.find_first_not_of("0123456789") == std::string::npos && std::stoi(n) > 0 && std::stoi(n) <= 86400) return;
            bad(where + ": timer.start takes 1 to 86400 seconds.");
        }
        if (a.rfind("open:https://", 0) == 0 && a.size() <= 500 && a.size() > 13 &&
            std::all_of(a.begin(), a.end(), [](char c) { return c > 32 && c < 127 && c != '"' && c != '<' && c != '>' && c != '\\'; })) return;
        bad(where + " has an unsupported action \"" + a + "\".");
    }
    Node node(const Json& j, int depth, const std::string& where) {
        if (++nodes > kMaxNodes) bad("The layout has more than " + std::to_string(kMaxNodes) + " elements.");
        if (depth > kMaxTreeDepth) bad("The layout is nested too deeply.");
        onlyKeys(j, { "type", "text", "value", "max", "when", "action", "icon", "color", "align", "justify", "size", "weight",
                      "gap", "padding", "grow", "width", "height", "lines", "children" }, where);
        auto t = kTypes.find(j["type"].string());
        if (t == kTypes.end()) bad(where + " has an unknown type \"" + j["type"].string() + "\".");
        Node n;
        n.type = t->second;
        n.text = binding(str(j, "text", 400, n.type == NodeType::Text || n.type == NodeType::Image, where), where);
        if (auto* v = j.find("value")) {
            if (v->isNumber()) n.value = { v->dump(0), false };
            else n.value = binding(str(j, "value", 200, true, where), where);
        } else if (n.type == NodeType::Progress || n.type == NodeType::Ring || n.type == NodeType::Graph) bad(where + " needs \"value\".");
        n.max = num(j, "max", 1, 0.000001, 1e15, where);
        if (auto w = str(j, "when", 120, false, where); !w.empty()) {
            path(w[0] == '!' ? w.substr(1) : w, where);
            n.when = { w, true };
        }
        n.icon = str(j, "icon", 40, n.type == NodeType::Icon, where);
        if (!n.icon.empty() && !iconNames().count(n.icon)) bad(where + ": there is no icon named \"" + n.icon + "\".");
        n.action = str(j, "action", 500, n.type == NodeType::Button, where);
        if (!n.action.empty()) {
            if (n.type != NodeType::Button) bad(where + ": only buttons can have an action.");
            checkAction(n.action, where);
        }
        if (n.type == NodeType::Button && n.icon.empty() && n.text.source.empty()) bad(where + " needs \"text\" or \"icon\".");
        if (j.has("color")) { n.color = str(j, "color", 10, true, where); checkColor(n.color, where); }
        auto pick = [&](const char* key, std::string& out, std::initializer_list<const char*> allowed) {
            if (!j.has(key)) return;
            out = str(j, key, 10, true, where);
            if (std::none_of(allowed.begin(), allowed.end(), [&](const char* a) { return out == a; })) bad(where + ": \"" + key + "\" has an unknown value.");
        };
        pick("align", n.align, { "start", "center", "end", "stretch" });
        pick("justify", n.justify, { "start", "center", "end", "between" });
        n.size = num(j, "size", n.type == NodeType::Icon ? 20 : 14, 8, 200, where);
        n.weight = num(j, "weight", 400, 100, 900, where);
        n.gap = num(j, "gap", 8, 0, 100, where);
        n.padding = num(j, "padding", 0, 0, 100, where);
        n.grow = num(j, "grow", 0, 0, 10, where);
        n.width = num(j, "width", 0, 0, 800, where);
        n.height = num(j, "height", 0, 0, 600, where);
        n.lines = static_cast<int>(num(j, "lines", 1, 1, 20, where));
        if (n.type == NodeType::Image && !files.count(n.text.source)) bad(where + ": the image \"" + n.text.source + "\" is not in the package.");
        if (auto* c = j.find("children")) {
            if (n.type != NodeType::Column && n.type != NodeType::Row && n.type != NodeType::Stack) bad(where + " cannot have children.");
            if (!c->isArray()) bad(where + ": \"children\" must be a list.");
            for (size_t i = 0; i < c->items().size(); ++i)
                n.children.push_back(node(c->items()[i], depth + 1, where + "." + std::to_string(i + 1)));
        }
        return n;
    }
    void setting(const Json& j) {
        const std::string where = "A setting";
        onlyKeys(j, { "id", "title", "type", "default", "min", "max", "options" }, where);
        Setting s;
        s.id = str(j, "id", 40, true, where);
        if (!identifier(s.id, false)) bad("The setting id \"" + s.id + "\" may only use a-z, 0-9, - and _.");
        if (std::any_of(m.settings.begin(), m.settings.end(), [&](auto& o) { return o.id == s.id; })) bad("The setting \"" + s.id + "\" is defined twice.");
        s.title = str(j, "title", 80, true, where);
        s.type = str(j, "type", 10, true, where);
        s.fallback = j["default"];
        if (s.type == "text") { if (!s.fallback.isString() || s.fallback.string().size() > 200) bad("The setting \"" + s.id + "\" needs a text default."); }
        else if (s.type == "toggle") { if (!s.fallback.isBool()) bad("The setting \"" + s.id + "\" needs a true or false default."); }
        else if (s.type == "number") {
            s.min = num(j, "min", 0, -1e9, 1e9, where);
            s.max = num(j, "max", 100, -1e9, 1e9, where);
            if (s.min >= s.max || !s.fallback.isNumber() || s.fallback.number() < s.min || s.fallback.number() > s.max)
                bad("The setting \"" + s.id + "\" needs a default between min and max.");
        } else if (s.type == "choice") {
            for (auto& o : j["options"].items()) {
                if (!o.isString() || o.string().empty() || o.string().size() > 60) bad("The setting \"" + s.id + "\" has an invalid option.");
                s.options.push_back(o.string());
            }
            if (s.options.size() < 2 || s.options.size() > 20 || std::find(s.options.begin(), s.options.end(), s.fallback.string()) == s.options.end())
                bad("The setting \"" + s.id + "\" needs 2 to 20 options and a default that is one of them.");
        } else bad("The setting \"" + s.id + "\" has an unknown type.");
        m.settings.push_back(std::move(s));
    }
    Manifest run() {
        size_t total = 0;
        if (files.size() > kMaxFiles) bad("The package has too many files.");
        for (auto& [name, data] : files) {
            if (!safePath(name)) bad("The package has an unsafe file name.");
            if (data.size() > kMaxFileBytes) bad("\"" + name + "\" is larger than 2 MB.");
            total += data.size();
            bool png = endsWith(name, ".png"), jpg = endsWith(name, ".jpg");
            if (png && data.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0) bad("\"" + name + "\" is not a PNG image.");
            if (jpg && data.compare(0, 3, "\xFF\xD8\xFF") != 0) bad("\"" + name + "\" is not a JPEG image.");
            if (!png && !jpg && !endsWith(name, ".json") && !endsWith(name, ".txt") && !endsWith(name, ".md"))
                bad("\"" + name + "\" is not an allowed file type. Packages hold JSON, PNG, JPG, TXT and MD files.");
        }
        if (total > kMaxUnpackedBytes) bad("The package is larger than 8 MB when unpacked.");
        auto mf = files.find("manifest.json");
        if (mf == files.end()) bad("The package has no manifest.json.");
        Json j = Json::parse(mf->second);
        onlyKeys(j, { "format", "id", "name", "version", "author", "description", "size", "island", "data", "settings", "layout", "compact" }, "The manifest");
        if (!j["format"].isNumber()) bad("The manifest needs \"format\".");
        if (j["format"].number() > kFormatVersion) bad("This widget needs a newer version of Vitrine.");
        if (j["format"].number() != kFormatVersion) bad("The manifest has an unknown format version.");
        m.id = str(j, "id", 80, true, "The manifest");
        if (!identifier(m.id, true) || m.id.find('.') == std::string::npos || !safePath(m.id))
            bad("The widget id must look like \"yourname.widget\" and use only a-z, 0-9, -, _ and dots.");
        m.name = str(j, "name", 60, true, "The manifest");
        m.version = str(j, "version", 20, true, "The manifest");
        if (m.version.find_first_not_of("0123456789.") != std::string::npos) bad("The widget version must look like 1.0.0.");
        m.author = str(j, "author", 80, false, "The manifest");
        m.description = str(j, "description", 300, false, "The manifest");
        if (auto* s = j.find("size")) {
            onlyKeys(*s, { "width", "height", "minWidth", "minHeight", "maxWidth", "maxHeight" }, "\"size\"");
            auto get = [&](const char* k, int f, int lo, int hi) { return static_cast<int>(num(*s, k, f, lo, hi, "\"size\"")); };
            m.width = get("width", 240, 80, 800);
            m.height = get("height", 140, 40, 600);
            m.minWidth = get("minWidth", std::min(120, m.width), 80, m.width);
            m.minHeight = get("minHeight", std::min(60, m.height), 40, m.height);
            m.maxWidth = get("maxWidth", 800, m.width, 800);
            m.maxHeight = get("maxHeight", 600, m.height, 600);
        }
        m.island = boolean(j, "island", "The manifest");
        if (auto* d = j.find("data")) {
            if (!d->isArray()) bad("\"data\" must be a list.");
            for (auto& p : d->items()) {
                if (!providers().count(p.string())) bad("There is no data provider named \"" + p.string() + "\".");
                m.data.insert(p.string());
            }
        }
        if (auto* s = j.find("settings")) {
            if (!s->isArray() || s->items().size() > 20) bad("\"settings\" must be a list of at most 20 settings.");
            for (auto& x : s->items()) setting(x);
        }
        auto tree = [&](const char* key) {
            std::string file = str(j, key, 120, true, "The manifest");
            auto f = files.find(file);
            if (f == files.end()) bad("The package has no \"" + file + "\".");
            return node(Json::parse(f->second), 0, file);
        };
        m.layout = tree("layout");
        if (j.has("compact")) {
            if (!m.island) bad("\"compact\" needs \"island\": true.");
            m.compact = tree("compact");
            m.hasCompact = true;
        }
        return std::move(m);
    }
};

std::string format(const Json& v, const std::string& filter) {
    char b[64];
    double n = v.isBool() ? (v.boolean() ? 1 : 0) : v.number();
    if (filter == "percent") { std::snprintf(b, sizeof b, "%.0f%%", n * 100); return b; }
    if (filter == "round") { std::snprintf(b, sizeof b, "%.0f", n); return b; }
    if (filter == "bytes") {
        const char* units[] = { "B", "KB", "MB", "GB", "TB" };
        int u = 0;
        while (n >= 1000 && u < 4) { n /= 1024; ++u; }
        std::snprintf(b, sizeof b, u && n < 10 ? "%.1f %s" : "%.0f %s", n, units[u]);
        return b;
    }
    if (filter == "duration") {
        long long s = static_cast<long long>(std::max(0.0, n));
        if (s >= 3600) std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
        else std::snprintf(b, sizeof b, "%lld:%02lld", s / 60, s % 60);
        return b;
    }
    std::string s = v.isString() ? v.string() : v.isNull() ? "" : v.isBool() ? (v.boolean() ? "on" : "off") : v.dump(0);
    if (filter == "upper") std::transform(s.begin(), s.end(), s.begin(), [](char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; });
    return s;
}

} // namespace

const std::map<std::string, std::set<std::string>>& providers() {
    static const std::map<std::string, std::set<std::string>> p = {
        { "clock", { "time", "seconds", "hour", "minute", "day", "weekday", "month", "year", "date", "dayProgress" } },
        { "battery", { "present", "level", "charging", "saver", "remaining" } },
        { "system", { "cpu", "memory", "memoryUsed", "memoryTotal", "disk", "diskFree", "uptime" } },
        { "network", { "connected", "name", "kind" } },
        { "media", { "active", "title", "artist", "app", "playing", "position", "duration", "progress" } },
        { "timer", { "active", "running", "remaining", "total", "progress" } },
    };
    return p;
}

const std::set<std::string>& iconNames() {
    static const std::set<std::string> n = {
        "logo", "search", "settings", "close", "minimize", "maximize", "restore", "back", "forward", "up", "down", "plus", "minus", "check",
        "play", "pause", "next", "previous", "music", "timer", "pulse", "battery", "bolt", "wifi", "ethernet", "offline", "bluetooth",
        "volume", "mute", "sun", "moon", "power", "lock", "signout", "restart", "sleep", "folder", "file", "home", "desktop", "download",
        "document", "picture", "video", "drive", "trash", "star", "list", "grid", "preview", "widget", "pin", "unpin", "hide", "more",
        "copy", "cut", "paste", "rename", "calendar", "cpu", "memory", "window", "chevron", "tray", "bell", "info", "dice",
    };
    return n;
}

Manifest validate(const Files& files) { return Validator{ files }.run(); }

Package load(Files files) {
    Package p;
    p.manifest = validate(files);
    p.files = std::move(files);
    return p;
}

Package readPackage(const std::string& bytes) {
    if (bytes.size() > kMaxPackageBytes) bad("The package is larger than 8 MB.");
    mz_zip_archive z{};
    if (!mz_zip_reader_init_mem(&z, bytes.data(), bytes.size(), 0)) bad("This file is not a widget package.");
    struct Close { mz_zip_archive* z; ~Close() { mz_zip_reader_end(z); } } close{ &z };
    Files files;
    size_t total = 0;
    unsigned count = mz_zip_reader_get_num_files(&z);
    if (count > 2 * kMaxFiles) bad("The package has too many files.");
    for (unsigned i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&z, i, &st)) bad("The package is damaged.");
        if (st.m_is_directory) continue;
        std::string name = st.m_filename;
        std::replace(name.begin(), name.end(), '\\', '/'); // Windows PowerShell 5.1 writes zips this way
        if (!safePath(name)) bad("The package has an unsafe file name.");
        if (st.m_is_encrypted || !st.m_is_supported) bad("The package uses an unsupported zip feature.");
        if (st.m_uncomp_size > kMaxFileBytes) bad("\"" + name + "\" is larger than 2 MB.");
        total += static_cast<size_t>(st.m_uncomp_size);
        if (total > kMaxUnpackedBytes) bad("The package is larger than 8 MB when unpacked.");
        std::string data(static_cast<size_t>(st.m_uncomp_size), '\0');
        if (!data.empty() && !mz_zip_reader_extract_to_mem(&z, i, data.data(), data.size(), 0)) bad("The package is damaged.");
        if (!files.emplace(name, std::move(data)).second) bad("The package holds the same file twice.");
    }
    return load(std::move(files));
}

std::string writePackage(const Files& files) {
    validate(files);
    mz_zip_archive z{};
    if (!mz_zip_writer_init_heap(&z, 0, 64 * 1024)) bad("Could not create the package.");
    struct Close { mz_zip_archive* z; ~Close() { mz_zip_writer_end(z); } } close{ &z };
    for (auto& [name, data] : files)
        if (!mz_zip_writer_add_mem(&z, name.c_str(), data.data(), data.size(), MZ_BEST_COMPRESSION)) bad("Could not add \"" + name + "\" to the package.");
    void* p = nullptr;
    size_t n = 0;
    if (!mz_zip_writer_finalize_heap_archive(&z, &p, &n)) bad("Could not finish the package.");
    std::string out(static_cast<char*>(p), n);
    mz_free(p);
    return out;
}

std::string expand(const Binding& b, const Lookup& lookup) {
    if (!b.dynamic) return b.source;
    std::string out;
    for (size_t i = 0; i < b.source.size(); ++i) {
        size_t e = b.source[i] == '{' ? b.source.find('}', i) : std::string::npos;
        if (e == std::string::npos) { out += b.source[i]; continue; }
        std::string inner = b.source.substr(i + 1, e - i - 1);
        size_t bar = inner.find('|');
        out += format(lookup(inner.substr(0, bar)), bar == std::string::npos ? "" : inner.substr(bar + 1));
        i = e;
    }
    return out;
}

double evaluate(const Binding& b, const Lookup& lookup) {
    // A lone placeholder keeps full precision; anything else is read back from its text.
    if (b.dynamic && b.source.front() == '{' && b.source.find('}') == b.source.size() - 1) {
        Json v = lookup(b.source.substr(1, b.source.find_first_of("|}") - 1));
        return v.isBool() ? (v.boolean() ? 1 : 0) : v.number();
    }
    return std::strtod(expand(b, lookup).c_str(), nullptr);
}

bool truthy(const Binding& b, const Lookup& lookup) {
    if (b.source.empty()) return true;
    bool negate = b.source[0] == '!';
    Json v = lookup(negate ? b.source.substr(1) : b.source);
    bool t = v.isBool() ? v.boolean() : v.isNumber() ? v.number() != 0 : !v.string().empty();
    return t != negate;
}

} // namespace vt::widget
