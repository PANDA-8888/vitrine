// Declarative widget packages: manifest, layout tree, validation and zip import/export.
// The format is documented in docs/WIDGETS.md.
#pragma once
#include "json.h"
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace vt::widget {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxPackageBytes = 8u << 20;
constexpr size_t kMaxFileBytes = 2u << 20;
constexpr size_t kMaxUnpackedBytes = 8u << 20;
constexpr int kMaxFiles = 64;
constexpr int kMaxNodes = 200;
constexpr int kMaxTreeDepth = 12;

enum class NodeType { Column, Row, Stack, Text, Icon, Image, Progress, Ring, Graph, Button, Spacer, Divider };

// A value that is either a literal or text with {provider.field|filter} placeholders.
struct Binding {
    std::string source;
    bool dynamic = false;
};

struct Node {
    NodeType type = NodeType::Column;
    Binding text;        // text, button label, icon name, image asset
    Binding value;       // progress, ring and graph value
    double max = 1;
    Binding when;        // shown when truthy, or with a leading '!' when falsy
    std::string action;  // button only
    std::string icon;    // button only
    std::string color = "text";
    std::string align = "start", justify = "start";
    double size = 14, weight = 400, gap = 8, padding = 0, grow = 0, width = 0, height = 0;
    int lines = 1;
    std::vector<Node> children;
};

struct Setting {
    std::string id, title, type; // text, toggle, number, choice
    Json fallback;
    double min = 0, max = 100;
    std::vector<std::string> options;
};

struct Manifest {
    std::string id, name, version, author, description;
    int width = 240, height = 140, minWidth = 120, minHeight = 60, maxWidth = 800, maxHeight = 600;
    bool island = false;
    std::set<std::string> data;
    std::vector<Setting> settings;
    Node layout;
    bool hasCompact = false;
    Node compact;
};

using Files = std::map<std::string, std::string>; // path inside the package -> bytes

struct Package {
    Manifest manifest;
    Files files;
};

// Provider -> fields. Widgets may only bind to fields of providers they declare.
const std::map<std::string, std::set<std::string>>& providers();
const std::set<std::string>& iconNames();

// All of these throw std::runtime_error with a message that is fit to show to the user.
Manifest validate(const Files& files);
Package readPackage(const std::string& zipBytes);
std::string writePackage(const Files& files);
Package load(Files files);

using Lookup = std::function<Json(const std::string& path)>;
std::string expand(const Binding& b, const Lookup& lookup);
double evaluate(const Binding& b, const Lookup& lookup);
bool truthy(const Binding& b, const Lookup& lookup);

} // namespace vt::widget
