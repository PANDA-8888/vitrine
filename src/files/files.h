// Vitrine Files: model, search and file operations.
#pragma once
#include "../ui/window.h"
#include <atomic>

namespace vt::files {

struct Entry {
    std::wstring name, path;
    uint64_t size = 0;
    FILETIME modified{};
    DWORD attributes = 0;
    bool folder() const { return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }
    std::wstring extension() const; // lower case, with the dot
};
using Entries = std::vector<Entry>;

std::wstring longPath(const std::wstring& p); // adds \\?\ when needed
std::wstring parentOf(const std::wstring& p);
std::wstring leafOf(const std::wstring& p);
std::wstring join(const std::wstring& folder, const std::wstring& name);
bool statEntry(const std::wstring& path, Entry& out);
std::wstring sizeText(uint64_t bytes);
std::wstring dateText(const FILETIME& t);
std::wstring typeText(const Entry& e);

// Reads a folder on a worker. `done` runs on the UI thread with an error for the user, or none.
using Cancel = std::shared_ptr<std::atomic<bool>>;
void listFolder(const std::wstring& path, bool hidden, Cancel cancel, std::function<void(Entries, std::wstring error)> done);

enum class Kind { Any, Folders, Documents, Pictures, Music, Videos, Archives, Code };
enum class When { Any, Today, Week, Month, Year };
struct Query {
    std::wstring text, folder;
    bool everywhere = false;
    Kind kind = Kind::Any;
    When when = When::Any;
};
struct SearchUpdate {
    Entries found;
    bool finished = false;
    std::wstring source; // "Windows index" or "Scanning"
    std::wstring at;     // folder being scanned
    uint64_t visited = 0;
};
bool kindMatches(Kind k, const Entry& e);
bool whenMatches(When w, const FILETIME& t);
// Streams results in batches to the UI thread until finished or cancelled.
void search(const Query& q, Cancel cancel, std::function<void(SearchUpdate)> update);

struct Operation {
    enum class Type { Copy, Move, Recycle, Delete, Rename, NewFolder } type = Type::Copy;
    std::vector<std::wstring> sources;
    std::wstring target; // folder, or the new name
};
struct Progress {
    std::wstring title, item;
    float fraction = 0;
    bool finished = false, cancelled = false;
    std::wstring error;
    std::vector<std::wstring> created;
};
// Runs on its own thread through the Windows shell, which handles conflicts, permissions,
// elevation and the Recycle Bin.
void perform(const Operation& op, HWND owner, Cancel cancel, std::function<void(Progress)> update);

bool copyToClipboard(HWND h, const std::vector<std::wstring>& paths, bool cut);
bool pasteFromClipboard(HWND h, std::vector<std::wstring>& paths, bool& move);
bool canPaste();

} // namespace vt::files
