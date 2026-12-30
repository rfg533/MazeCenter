// Maze Center without its window: finds the launcher, compares the mods with the catalogue, downloads, installs, takes back.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "Zip.h"

namespace core {

using Path = std::wstring;
using Bytes = std::vector<uint8_t>;

// ---- Text and files ----

inline std::wstring Wide(const std::string& t) {
    std::wstring o(MultiByteToWideChar(CP_UTF8, 0, t.data(), (int)t.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, t.data(), (int)t.size(), o.data(), (int)o.size());
    return o;
}
inline std::string Utf8(const std::wstring& t) {
    std::string o(WideCharToMultiByte(CP_UTF8, 0, t.data(), (int)t.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, t.data(), (int)t.size(), o.data(), (int)o.size(), nullptr, nullptr);
    return o;
}
inline bool IsFolder(const Path& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_DIRECTORY; }
inline bool IsFile(const Path& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
inline int64_t SizeOf(const Path& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) && !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? (int64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow : -1;
}
inline Path Parent(const Path& p) { const size_t i = p.find_last_of(L'\\'); return i == Path::npos ? Path() : p.substr(0, i); }
inline Path NameOf(const Path& p) { return p.substr(p.find_last_of(L'\\') + 1); }
inline Path Slashes(Path p) { std::replace(p.begin(), p.end(), L'/', L'\\'); return p; }
inline Path Env(const wchar_t* name) { wchar_t b[1024]; const DWORD n = GetEnvironmentVariableW(name, b, 1024); return n && n < 1024 ? Path(b, n) : Path(); }

struct File {
    HANDLE h;
    File(const Path& p, DWORD access, DWORD how, DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE) : h(CreateFileW(p.c_str(), access, share, nullptr, how, 0, nullptr)) {}
    File(const File&) = delete;
    ~File() { Close(); }
    void Close() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h), h = INVALID_HANDLE_VALUE; }
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
    bool Write(const void* d, size_t n) { DWORD w = 0; return WriteFile(h, d, (DWORD)n, &w, nullptr) && w == n; }
};
inline bool ReadAll(const Path& p, std::string* out, int64_t most = 64 << 20) {
    const int64_t n = SizeOf(p);
    if (n < 0 || n > most) return false;
    File f(p, GENERIC_READ, OPEN_EXISTING);
    out->resize((size_t)n);
    DWORD got = 0;
    if (!f || !ReadFile(f.h, out->data(), (DWORD)n, &got, nullptr)) return false;
    out->resize(got);
    return true;
}
inline bool MakeFolders(const Path& p) {
    if (p.size() < 3 || IsFolder(p)) return p.size() >= 2;
    return MakeFolders(Parent(p)) && (CreateDirectoryW(p.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
}
inline bool WriteAll(const Path& p, const void* d, size_t n) {
    if (!MakeFolders(Parent(p))) return false;
    const Path fresh = p + L".tmp";
    {
        File f(fresh, GENERIC_WRITE, CREATE_ALWAYS, 0);
        if (!f || !f.Write(d, n)) return false;
    }
    return MoveFileExW(fresh.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
}
inline std::vector<Path> Names(const Path& pattern, bool folders) {
    std::vector<Path> out;
    WIN32_FIND_DATAW d;
    const HANDLE h = FindFirstFileW(pattern.c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        const Path n = d.cFileName;
        if (n != L"." && n != L".." && folders == !!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(n);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return out;
}
// Only for folders of our own data.
inline void Wipe(const Path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || a & FILE_ATTRIBUTE_REPARSE_POINT) return;
    for (const Path& f : Names(p + L"\\*", false)) DeleteFileW((p + L"\\" + f).c_str());
    for (const Path& f : Names(p + L"\\*", true)) Wipe(p + L"\\" + f);
    RemoveDirectoryW(p.c_str());
}

struct Sha {
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha() { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0); }
    ~Sha() { if (h) BCryptDestroyHash(h); }
    void Add(const void* d, size_t n) { BCryptHashData(h, (PUCHAR)d, (ULONG)n, 0); }
    std::string Done() {
        uint8_t b[32] = {};
        BCryptFinishHash(h, b, 32, 0);
        std::string o;
        for (const uint8_t x : b) o += "0123456789abcdef"[x >> 4], o += "0123456789abcdef"[x & 15];
        return o;
    }
};
inline std::string HashOf(const void* d, size_t n) { Sha s; s.Add(d, n); return s.Done(); }
inline std::string HashFile(const Path& p) {
    File f(p, GENERIC_READ, OPEN_EXISTING);
    if (!f) return {};
    Sha s;
    Bytes b(1 << 20);
    for (DWORD got = 0;;) {
        if (!ReadFile(f.h, b.data(), (DWORD)b.size(), &got, nullptr)) return {};
        if (!got) return s.Done();
        s.Add(b.data(), got);
    }
}

// "1.10.0" is newer than "1.9".
inline int Compare(const std::string& a, const std::string& b) {
    const char *p = a.c_str(), *q = b.c_str();
    for (int i = 0; i < 4; i++) {
        const long x = strtol(p, (char**)&p, 10), y = strtol(q, (char**)&q, 10);
        if (x != y) return x < y ? -1 : 1;
        p += *p == '.', q += *q == '.';
    }
    return 0;
}

// ---- The launcher ----

struct Launcher {
    Path root, name;
    std::string hook, vise; // versions, empty when not there
    bool hookInMods = false, hasVise = false;
    bool Works() const { return hookInMods || hasVise; }
    Path Mods() const { return root + L"\\mods"; }
    Path Plugins() const { return hookInMods ? root + L"\\mods" : root + L"\\plugins"; }    // where the .asi files belong
    Path Other() const { return hookInMods ? root + L"\\plugins" : root + L"\\mods"; }      // and where they mustn't be as well
};

inline std::string FileVersion(const Path& p) {
    DWORD none = 0;
    const DWORD n = GetFileVersionInfoSizeW(p.c_str(), &none);
    if (!n) return {};
    Bytes b(n);
    VS_FIXEDFILEINFO* v = nullptr;
    UINT size = 0;
    if (!GetFileVersionInfoW(p.c_str(), 0, n, b.data()) || !VerQueryValueW(b.data(), L"\\", (void**)&v, &size) || !v || !(v->dwFileVersionMS | v->dwFileVersionLS)) return {};
    return std::to_string(v->dwFileVersionMS >> 16) + "." + std::to_string(v->dwFileVersionMS & 0xFFFF) + "." + std::to_string(v->dwFileVersionLS >> 16);
}
// The version after WORDS in the first part of a log.
inline std::string VersionIn(const Path& log, const std::string& words) {
    std::string t;
    if (!ReadAll(log, &t)) return {};
    const size_t i = t.substr(0, 1 << 16).find(words);
    if (i == std::string::npos) return {};
    size_t a = i + words.size(), b = a;
    while (b < t.size() && (isdigit((uint8_t)t[b]) || t[b] == '.')) b++;
    return t.substr(a, b - a);
}

// The player may choose the mods or the plugins folder too.
inline Launcher Look(Path p) {
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    for (const wchar_t* inner : {L"mods", L"plugins", L"scripts"}) if (!_wcsicmp(NameOf(p).c_str(), inner)) { p = Parent(p); break; }
    Launcher l;
    l.root = p, l.name = NameOf(p);
    if (!_wcsicmp(l.name.c_str(), L"bin")) l.name = NameOf(Parent(p));
    l.hookInMods = IsFile(p + L"\\mods\\ViceHook.dll"), l.hasVise = IsFile(p + L"\\vise_core.dll");
    if (l.hookInMods && (l.hook = FileVersion(p + L"\\mods\\ViceHook.dll")).empty()) l.hook = VersionIn(p + L"\\mods\\ViceHook.log", "ViceHook ");
    if (l.hasVise && (l.vise = VersionIn(p + L"\\vise.log", "bootstrap started; version=")).empty()) l.vise = FileVersion(p + L"\\vise_core.dll");
    return l;
}

inline std::vector<Path> RunningPrograms() {
    std::vector<Path> out;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{sizeof(e)};
    for (BOOL more = Process32FirstW(snap, &e); more; more = Process32NextW(snap, &e)) {
        const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        wchar_t name[1024];
        DWORD n = 1024;
        if (h && QueryFullProcessImageNameW(h, 0, name, &n)) out.push_back(Path(name, n));
        if (h) CloseHandle(h);
    }
    CloseHandle(snap);
    return out;
}
inline bool Under(const Path& p, const Path& folder) { return p.size() > folder.size() && p[folder.size()] == L'\\' && !_wcsnicmp(p.c_str(), folder.c_str(), folder.size()); }
// The name of a program that keeps the mods open, or nothing. A launcher that waits beside the game doesn't.
inline Path InTheWay(const Launcher& l, const std::vector<Path>& running = RunningPrograms()) {
    for (const Path& p : running) {
        Path n = NameOf(p);
        for (wchar_t& c : n) c = towlower(c);
        if (Under(p, l.root) && n.find(L"launcher") == Path::npos && n.find(L"crash") == Path::npos) return NameOf(p);
    }
    return {};
}

// Running first, then the folders launchers use, then any folder there that looks the same.
inline std::vector<Launcher> FindLaunchers(const Path& local = Env(L"LOCALAPPDATA"), const std::vector<Path>& running = RunningPrograms()) {
    std::vector<Launcher> out;
    auto add = [&out](const Path& p) {
        const Launcher l = Look(p);
        if (!l.Works()) return;
        for (const Launcher& o : out) if (!_wcsicmp(o.root.c_str(), l.root.c_str())) return;
        out.push_back(l);
    };
    for (const Path& p : running) if (Under(p, local) || IsFile(Parent(p) + L"\\vise_core.dll") || IsFile(Parent(p) + L"\\mods\\ViceHook.dll")) add(Parent(p));
    if (local.empty()) return out;
    for (const wchar_t* n : {L"VODKA", L"larp", L"Darner", L"victory", L"Tequila", L"LMB Translation\\bin"}) add(local + L"\\" + n);
    for (const Path& n : Names(local + L"\\*", true)) add(local + L"\\" + n), add(local + L"\\" + n + L"\\bin");
    return out;
}

// ---- The catalogue ----

struct Item {
    std::string hash, path; // the path with /
    int64_t size = 0;
    bool plugin = false; // belongs next to the .asi, else in mods
};
struct Mod {
    std::string id, name, version, tag, zipName, zipHash, listHash;
    int64_t zipSize = 0, size = 0;
    bool needsVise = false;
    std::string needs; // another mod
    std::vector<Item> items;
    std::map<std::string, std::string> known; // hash of an .asi -> its version
};
struct Catalog {
    std::vector<Mod> mods;
    std::string version, hash, path; // the newest Maze Center
    int64_t size = 0;
    const Mod* Find(const std::string& id) const { for (const Mod& m : mods) if (m.id == id) return &m; return nullptr; }
};

inline std::vector<std::string> Split(const std::string& t, char by) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= t.size();) {
        size_t b = t.find(by, a);
        if (b == std::string::npos) b = t.size();
        out.push_back(t.substr(a, b - a));
        if (out.back().size() && out.back().back() == '\r') out.back().pop_back();
        a = b + 1;
    }
    return out;
}
// A list from the internet must not reach any file but the mod's own.
inline bool SafePath(const std::string& id, const std::string& p, bool plugin) {
    for (const char c : p) if (!isalnum((uint8_t)c) && c != '_' && c != '.' && c != '/' && c != '-') return false;
    if (p.empty() || p.size() > 120 || p.find("..") != std::string::npos || p.find("//") != std::string::npos) return false;
    if (plugin) return p == id + ".asi" || p == id + ".png";
    return p.rfind("stream/addon/maze_", 0) == 0 || p.rfind("textures/maze_", 0) == 0;
}
inline bool IsHash(const std::string& h) { return h.size() == 64 && h.find_first_not_of("0123456789abcdef") == std::string::npos; }
inline bool IsWord(const std::string& t) { return !t.empty() && t.size() < 60 && t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-_") == std::string::npos && t.find("..") == std::string::npos; }

inline bool ReadCatalog(const std::string& text, Catalog* out) {
    Catalog c;
    const auto lines = Split(text, '\n');
    if (lines.empty() || lines[0] != "maze-center\t1") return false;
    for (const std::string& line : lines) {
        const auto f = Split(line, '\t');
        if (f[0] == "center" && f.size() >= 5 && IsHash(f[3])) c.version = f[1], c.size = atoll(f[2].c_str()), c.hash = f[3], c.path = f[4];
        else if (f[0] == "mod" && f.size() >= 12) {
            Mod m;
            m.id = f[1], m.name = f[2], m.version = f[3], m.tag = f[4], m.size = atoll(f[5].c_str()), m.zipName = f[6], m.zipSize = atoll(f[7].c_str()), m.zipHash = f[8], m.listHash = f[9], m.needsVise = f[10] == "vise", m.needs = f[11];
            if (!IsWord(m.id) || m.id.rfind("Maze", 0) || !IsWord(m.tag) || !IsWord(m.zipName) || !IsHash(m.zipHash) || !IsHash(m.listHash)) return false;
            c.mods.push_back(m);
        } else if (f[0] == "known" && f.size() >= 4)
            for (Mod& m : c.mods) if (m.id == f[1]) m.known[f[3]] = f[2];
    }
    if (c.mods.empty()) return false;
    *out = std::move(c);
    return true;
}
inline bool ReadList(const std::string& text, Mod* m) {
    std::vector<Item> items;
    for (const std::string& line : Split(text, '\n')) {
        if (line.empty()) continue;
        const auto f = Split(line, ' ');
        if (f.size() != 4 || !IsHash(f[0])) return false;
        Item i{f[0], f[3], atoll(f[1].c_str()), f[2] == "p"};
        if (!SafePath(m->id, i.path, i.plugin) || i.size < 0) return false;
        items.push_back(i);
    }
    m->items = std::move(items);
    return !m->items.empty();
}

// ---- Downloads ----

struct Progress {
    std::atomic<int64_t> done{0}, all{0};
    std::atomic<bool> stop{false};
};
constexpr const wchar_t* AGENT = L"MazeCenter";

// Into a file, going on where an earlier try stopped. Follows GitHub's redirect to its file server.
inline bool WebFile(const wchar_t* host, const std::string& path, const Path& to, int64_t size, Progress* progress) {
    const HINTERNET web = WinHttpOpen(AGENT, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!web) return false;
    WinHttpSetTimeouts(web, 15000, 15000, 30000, 30000);
    bool good = false;
    const int64_t before = progress ? progress->done.load() : 0;
    if (!MakeFolders(Parent(to))) return WinHttpCloseHandle(web), false;
    for (int tries = 0; tries < 4 && !good && !(progress && progress->stop); tries++) {
        if (tries) Sleep(700u << tries);
        File f(to, GENERIC_WRITE, OPEN_ALWAYS, FILE_SHARE_READ);
        if (!f) break;
        int64_t have = SizeOf(to);
        if (size >= 0 && have > size) have = 0;
        if (size >= 0 && have == size && size) { good = true; break; }
        const HINTERNET site = WinHttpConnect(web, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
        const HINTERNET ask = site ? WinHttpOpenRequest(site, L"GET", Wide(path).c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
        const std::wstring range = have ? L"Range: bytes=" + std::to_wstring(have) + L"-" : L"";
        DWORD code = 0, n = sizeof(code);
        if (ask && WinHttpSendRequest(ask, range.empty() ? nullptr : range.c_str(), (DWORD)-1, nullptr, 0, 0, 0) && WinHttpReceiveResponse(ask, nullptr) &&
            WinHttpQueryHeaders(ask, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr) && (code == 200 || code == 206)) {
            if (code == 200) have = 0;
            LARGE_INTEGER at;
            at.QuadPart = have;
            SetFilePointerEx(f.h, at, nullptr, FILE_BEGIN);
            SetEndOfFile(f.h);
            Bytes b(1 << 18);
            for (DWORD got = 0;;) {
                if (progress) progress->done = before + have;
                if (progress && progress->stop) break;
                if (!WinHttpReadData(ask, b.data(), (DWORD)b.size(), &got)) break;
                if (!got) { good = size < 0 || have == size; break; }
                if ((size >= 0 && have + got > size) || (size < 0 && have + got > 16 << 20) || !f.Write(b.data(), got)) break;
                have += got;
            }
        } else if (code == 404) tries = 9;
        if (ask) WinHttpCloseHandle(ask);
        if (site) WinHttpCloseHandle(site);
    }
    WinHttpCloseHandle(web);
    if (progress) progress->done = good ? before + (size >= 0 ? size : 0) : before;
    return good;
}
// Tests put their own here.
inline std::function<bool(const wchar_t*, const std::string&, const Path&, int64_t, Progress*)> g_fetch = WebFile;

constexpr const wchar_t *RAW = L"raw.githubusercontent.com", *GITHUB = L"github.com";
constexpr const char* CATALOG = "/rfg533/MazeCenter/main/catalog/";

// A file of the catalogue. The kept copy is used when there is no internet.
inline bool LoadText(const Path& data, const std::string& name, const std::string& hash, std::string* out, bool* offline) {
    const Path kept = data + L"\\catalog\\" + Wide(name), fresh = kept + L".new";
    if (!hash.empty() && ReadAll(kept, out) && HashOf(out->data(), out->size()) == hash) return true;
    DeleteFileW(fresh.c_str());
    if (g_fetch(RAW, CATALOG + name, fresh, -1, nullptr) && ReadAll(fresh, out) && !out->empty() && (hash.empty() || HashOf(out->data(), out->size()) == hash)) {
        MoveFileExW(fresh.c_str(), kept.c_str(), MOVEFILE_REPLACE_EXISTING);
        return true;
    }
    DeleteFileW(fresh.c_str());
    if (!hash.empty()) return false;
    *offline = true;
    return ReadAll(kept, out);
}
inline bool LoadCatalog(const Path& data, Catalog* out, bool* offline) {
    std::string text;
    Catalog c;
    *offline = false;
    if (!LoadText(data, "catalog.txt", "", &text, offline) || !ReadCatalog(text, &c)) return false;
    for (Mod& m : c.mods) if (!LoadText(data, m.id + ".txt", m.listHash, &text, offline) || !ReadList(text, &m)) return false;
    *out = std::move(c);
    return true;
}

// ---- What is installed ----

enum class State { None, Good, Old, Broken, Misplaced, Unknown };
struct Status {
    State state = State::None;
    std::string version; // on the disk, when known
    int bad = 0;         // files missing or of another size
};
inline Path PlaceOf(const Launcher& l, const Item& i) { return (i.plugin ? l.Plugins() : l.Mods()) + L"\\" + Slashes(Wide(i.path)); }

inline Status Check(const Launcher& l, const Mod& m, bool thorough = false) {
    Status s;
    const Path file = L"\\" + Wide(m.id) + L".asi", here = l.Plugins() + file, there = l.Other() + file;
    const bool right = IsFile(here), wrong = IsFile(there);
    if (!right && !wrong) return s;
    const std::string hash = HashFile(right ? here : there);
    const auto k = m.known.find(hash);
    const bool newest = !m.items.empty() && std::any_of(m.items.begin(), m.items.end(), [&](const Item& i) { return i.hash == hash; });
    s.version = newest ? m.version : k != m.known.end() ? k->second : "";
    for (const Item& i : m.items) {
        const Path p = PlaceOf(l, i);
        if (SizeOf(p) != i.size || (thorough && HashFile(p) != i.hash)) s.bad++;
    }
    s.state = wrong ? State::Misplaced : newest ? s.bad ? State::Broken : State::Good : s.version.empty() ? State::Unknown : State::Old;
    return s;
}

// ---- Changes that can be taken back ----

// Every step is written down before it is made. What was there goes to the backup, and Undo puts it back.
class Change {
    Path folder_;
    File log_{L"", 0, OPEN_EXISTING};
    int count_ = 0;
    bool Note(const std::wstring& line) {
        const std::string t = Utf8(line + L"\n");
        return log_.Write(t.data(), t.size()) && FlushFileBuffers(log_.h);
    }
    bool Folders(const Path& p) {
        if (p.size() < 3 || IsFolder(p)) return true;
        return Folders(Parent(p)) && Note(L"D\t" + p) && (CreateDirectoryW(p.c_str(), nullptr) || IsFolder(p));
    }
public:
    std::wstring failed; // the file that couldn't be changed
    static Path Journal(const Path& folder) { return folder + L"\\steps.txt"; }
    bool Begin(const Path& folder, const std::wstring& what) {
        Wipe(folder);
        folder_ = folder;
        if (!MakeFolders(folder)) return false;
        log_.h = CreateFileW(Journal(folder).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        return log_ && Note(L"W\t" + what);
    }
    // Takes a file away. Fine when there is none.
    bool Away(const Path& p) {
        if (!IsFile(p)) return true;
        const Path kept = folder_ + L"\\" + std::to_wstring(count_++);
        if (Note(L"R\t" + p + L"\t" + kept) && MoveFileExW(p.c_str(), kept.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) return true;
        failed = p;
        return false;
    }
    bool Put(const Path& from, const Path& p, bool keepSource = false) {
        if (Folders(Parent(p)) && Away(p) && Note(L"N\t" + p) &&
            (keepSource ? CopyFileW(from.c_str(), p.c_str(), TRUE) : MoveFileExW(from.c_str(), p.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH))) return true;
        if (failed.empty()) failed = p;
        return false;
    }
    bool Finish() { const bool ok = Note(L"OK"); log_.Close(); return ok; }
    void Stop() { log_.Close(); }

    struct Last { bool there = false, finished = false; std::wstring what; };
    static Last Read(const Path& folder) {
        std::string t;
        Last l;
        if (!ReadAll(Journal(folder), &t)) return l;
        l.there = true;
        for (const std::string& s : Split(t, '\n')) {
            if (s == "OK") l.finished = true;
            if (s.rfind("W\t", 0) == 0) l.what = Wide(s.substr(2));
        }
        return l;
    }
    static bool Undo(const Path& folder) {
        std::string t;
        if (!ReadAll(Journal(folder), &t)) return false;
        auto lines = Split(t, '\n');
        bool good = true;
        for (size_t i = lines.size(); i--;) {
            const auto f = Split(Wide(lines[i]).empty() ? "" : lines[i], '\t');
            if (f.size() < 2) continue;
            const Path p = Wide(f[1]);
            if (f[0] == "N") good &= DeleteFileW(p.c_str()) || !IsFile(p);
            else if (f[0] == "D") RemoveDirectoryW(p.c_str()); // only when it is empty
            else if (f[0] == "R" && f.size() > 2) {
                const Path kept = Wide(f[2]);
                if (IsFile(kept)) good &= MakeFolders(Parent(p)) && MoveFileExW(kept.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH);
            }
        }
        if (good) Wipe(folder);
        return good;
    }
};

// ---- The work ----

enum class Error { None, Stopped, Running, NoVise, NoLoader, Internet, Damaged, Space, Files, Undo };
struct Result {
    Error error = Error::None;
    std::wstring detail;
    explicit operator bool() const { return error == Error::None; }
};

struct Center {
    Path data; // our own folder
    Launcher launcher;
    Catalog catalog;
    Progress progress;
    std::atomic<int> stage{0}; // 1 looks, 2 downloads, 3 installs
    std::function<std::vector<Path>()> running = [] { return RunningPrograms(); };

    Path Backup() const { return data + L"\\backup"; }
    Path Work() const { return data + L"\\download"; }

    // After a crash in the middle of a change. True when there was something to repair.
    bool Recover() {
        const auto last = Change::Read(Backup());
        return last.there && !last.finished && Change::Undo(Backup());
    }

    // With the mods they need, those first.
    std::vector<const Mod*> WithNeeds(const std::vector<std::string>& ids) const {
        std::vector<const Mod*> out;
        std::function<void(const std::string&)> add = [&](const std::string& id) {
            const Mod* m = catalog.Find(id);
            if (!m || std::find(out.begin(), out.end(), m) != out.end()) return;
            if (!m->needs.empty() && m->needs != id && Check(launcher, *catalog.Find(m->needs)).state == State::None) add(m->needs);
            out.push_back(m);
        };
        for (const auto& id : ids) add(id);
        return out;
    }

    // Installs, updates and repairs: brings every file to what the catalogue says.
    Result Install(const std::vector<std::string>& ids) {
        progress.done = 0, progress.all = 0, stage = 1;
        if (!launcher.Works()) return {Error::NoLoader};
        if (const Path p = InTheWay(launcher, running()); !p.empty()) return {Error::Running, p};
        const auto mods = WithNeeds(ids);
        for (const Mod* m : mods) if (m->needsVise && !launcher.hasVise) return {Error::NoVise, Wide(m->name)};

        struct Todo { const Item* item; Path from; bool keep; };
        std::vector<Todo> todo;
        struct Get { const Mod* mod; std::vector<const Item*> items; bool zip; };
        std::vector<Get> gets;
        int64_t load = 0, room = 0;
        auto staged = [&](const Item& i) { return Work() + L"\\" + Wide(i.hash); };
        for (const Mod* m : mods) {
            Get g{m, {}, false};
            int64_t bytes = 0;
            for (const Item& i : m->items) {
                if (progress.stop) return {Error::Stopped};
                const Path p = PlaceOf(launcher, i);
                if (SizeOf(p) == i.size && HashFile(p) == i.hash) continue;
                const Path stray = launcher.Other() + L"\\" + Slashes(Wide(i.path)); // in the wrong folder
                room += i.size;
                if (_wcsicmp(stray.c_str(), p.c_str()) && SizeOf(stray) == i.size && HashFile(stray) == i.hash) { todo.push_back({&i, stray, true}); continue; }
                todo.push_back({&i, staged(i), false});
                if (SizeOf(staged(i)) == i.size && HashFile(staged(i)) == i.hash) continue;
                g.items.push_back(&i), bytes += i.size;
            }
            if (g.items.empty()) continue;
            g.zip = bytes > m->zipSize;
            load += g.zip ? m->zipSize : bytes;
            gets.push_back(std::move(g));
        }
        ULARGE_INTEGER free1{}, free2{};
        MakeFolders(Work());
        GetDiskFreeSpaceExW(Work().c_str(), &free1, nullptr, nullptr), GetDiskFreeSpaceExW(launcher.root.c_str(), &free2, nullptr, nullptr);
        const int64_t need = room + load + (64 << 20);
        if ((int64_t)free1.QuadPart < need || (int64_t)free2.QuadPart < need) return {Error::Space, std::to_wstring((need >> 20) + 1)};

        progress.all = load, stage = 2;
        for (const Get& g : gets) {
            if (g.zip) {
                if (const Result r = FromZip(*g.mod, g.items); !r) return r;
                continue;
            }
            for (const Item* i : g.items) {
                const Path to = staged(*i);
                bool good = false;
                for (int k = 0; k < 2 && !good; k++) {
                    const int64_t before = progress.done;
                    if (!g_fetch(RAW, "/rfg533/" + g.mod->id + "/" + g.mod->tag + "/mods/" + i->path, to, i->size, &progress)) return {progress.stop ? Error::Stopped : Error::Internet, Wide(i->path)};
                    good = HashFile(to) == i->hash;
                    if (!good) DeleteFileW(to.c_str()), progress.done = before;
                }
                if (!good) return {Error::Damaged, Wide(i->path)};
            }
        }

        stage = 3;
        if (progress.stop) return {Error::Stopped};
        if (const Path p = InTheWay(launcher, running()); !p.empty()) return {Error::Running, p}; // started meanwhile
        std::vector<Path> stray;
        for (const Mod* m : mods) for (const Path& p : Misplaced(*m)) stray.push_back(p);
        if (todo.empty() && stray.empty()) return {};
        std::wstring what;
        for (const Mod* m : mods) what += (what.empty() ? L"" : L", ") + Wide(m->name + " " + m->version);
        Change change;
        if (!change.Begin(Backup(), L"+ " + what)) return {Error::Files, Backup()};
        bool good = true;
        for (const Todo& t : todo) if (!(good = change.Put(t.from, PlaceOf(launcher, *t.item), t.keep))) break;
        for (const Mod* m : mods) // settings and results come along
            for (const wchar_t* e : {L".ini", L".runs"}) {
                const Path n = L"\\" + Wide(m->id) + e;
                if (good && IsFile(launcher.Other() + n) && !IsFile(launcher.Plugins() + n)) good = change.Put(launcher.Other() + n, launcher.Plugins() + n, true);
            }
        for (const Path& p : stray) good = good && change.Away(p);
        return End(change, good);
    }

    // Our files in the folder they don't belong to.
    std::vector<Path> Misplaced(const Mod& m) const {
        std::vector<Path> out;
        for (const wchar_t* e : {L".asi", L".png", L".ini", L".runs"}) if (const Path p = launcher.Other() + L"\\" + Wide(m.id) + e; IsFile(p)) out.push_back(p);
        if (!launcher.hookInMods) // models and textures always belong in mods
            for (const Item& i : m.items) if (const Path p = launcher.Plugins() + L"\\" + Slashes(Wide(i.path)); !i.plugin && IsFile(p)) out.push_back(p);
        return out;
    }

    // Settings and results stay.
    Result Remove(const std::string& id) {
        progress.done = 0, progress.all = 0, stage = 3;
        const Mod* m = catalog.Find(id);
        if (!m) return {Error::Files};
        if (const Path p = InTheWay(launcher, running()); !p.empty()) return {Error::Running, p};
        Change change;
        if (!change.Begin(Backup(), L"- " + Wide(m->name))) return {Error::Files, Backup()};
        bool good = true;
        for (const Path& d : {launcher.Mods(), launcher.root + L"\\plugins"}) {
            for (const wchar_t* e : {L".asi", L".png", L".asi.old", L".png.old"}) good = good && change.Away(d + L"\\" + Wide(id) + e);
            for (const Item& i : m->items) good = good && (i.plugin || change.Away(d + L"\\" + Slashes(Wide(i.path))));
        }
        static const std::map<std::string, std::vector<const wchar_t*>> SCRIPTS = {{"MazeSpeedworks", {L"maze_speedworks_names.luau"}}, {"MazeWheels", {L"maze_wheels_names.luau"}}, {"MazeExhausts", {L"maze_exhausts_names.luau"}}, {"MazeDyno", {L"maze_dyno.luau", L"maze_dyno.png"}}};
        if (const auto s = SCRIPTS.find(id); s != SCRIPTS.end()) for (const wchar_t* n : s->second) good = good && change.Away(launcher.root + L"\\scripts\\" + n);
        const Result r = End(change, good);
        if (r) for (const Item& i : m->items) if (!i.plugin) for (Path d = Parent(PlaceOf(launcher, i)); Under(d, launcher.Mods()) && RemoveDirectoryW(d.c_str()); d = Parent(d)); // only when nothing is left in it
        return r;
    }

    Result Undo() {
        stage = 3;
        if (const Path p = InTheWay(launcher, running()); !p.empty()) return {Error::Running, p};
        return Change::Undo(Backup()) ? Result{} : Result{Error::Undo};
    }

    // The logs in one ZIP, without the player's name in the paths.
    bool PackLogs(const Path& to) const {
        zip::Writer z;
        const std::string user = Utf8(NameOf(Env(L"USERPROFILE")));
        auto add = [&](const Path& p, const std::string& as) {
            std::string t;
            if (!ReadAll(p, &t, 32 << 20)) return;
            for (size_t i = 0; user.size() && (i = t.find("\\" + user, i)) != std::string::npos;) t.replace(i, user.size() + 1, "\\<user>"), i += 7;
            for (size_t i = 0; user.size() && (i = t.find("/" + user, i)) != std::string::npos;) t.replace(i, user.size() + 1, "/<user>"), i += 7;
            z.Add(as, t);
        };
        for (const wchar_t* d : {L"mods", L"plugins"}) {
            for (const Path& n : Names(launcher.root + L"\\" + d + L"\\Maze*.log", false)) add(launcher.root + L"\\" + d + L"\\" + n, Utf8(d) + "/" + Utf8(n));
            add(launcher.root + L"\\" + d + L"\\ViceHook.log", Utf8(d) + "/ViceHook.log");
        }
        add(launcher.root + L"\\vise.log", "vise.log");
        std::string about = "Maze Center report\r\nLauncher: " + Utf8(launcher.name) + "\r\nViceHook in mods: " + (launcher.hookInMods ? launcher.hook.empty() ? "yes" : launcher.hook : "no") + "\r\nVISE: " + (launcher.hasVise ? launcher.vise.empty() ? "yes" : launcher.vise : "no") + "\r\n";
        static const char* STATES[] = {"not installed", "good", "old", "files missing", "in the wrong folder or twice", "unknown version"};
        for (const Mod& m : catalog.mods) { const Status s = Check(launcher, m, true); about += m.name + ": " + STATES[(int)s.state] + (s.version.empty() ? "" : ", " + s.version) + (s.state != State::None && s.bad ? ", " + std::to_string(s.bad) + " files differ" : "") + "\r\n"; }
        z.Add("about.txt", about);
        const std::string all = z.Done();
        return WriteAll(to, all.data(), all.size());
    }

private:
    Result End(Change& change, bool good) {
        if (good && change.Finish()) return Wipe(Work()), Result{};
        change.Stop();
        const std::wstring at = change.failed;
        return Change::Undo(Backup()) ? Result{Error::Files, at} : Result{Error::Undo, at};
    }
    Result FromZip(const Mod& m, const std::vector<const Item*>& items) {
        const Path at = Work() + L"\\" + Wide(m.zipName);
        bool good = false;
        for (int k = 0; k < 2 && !good; k++) {
            const int64_t before = progress.done;
            if (!g_fetch(GITHUB, "/rfg533/" + m.id + "/releases/download/" + m.tag + "/" + m.zipName, at, m.zipSize, &progress)) return {progress.stop ? Error::Stopped : Error::Internet, Wide(m.zipName)};
            good = HashFile(at) == m.zipHash;
            if (!good) DeleteFileW(at.c_str()), progress.done = before;
        }
        if (!good) return {Error::Damaged, Wide(m.zipName)};
        File f(at, GENERIC_READ, OPEN_EXISTING);
        const HANDLE map = f ? CreateFileMappingW(f.h, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
        auto view = map ? (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
        std::vector<zip::Entry> list;
        std::map<std::string, const zip::Entry*> by;
        good = view && zip::List(view, (size_t)m.zipSize, &list);
        for (const auto& e : list) by[e.name] = &e;
        Result r;
        Bytes b;
        for (const Item* i : items) {
            const auto e = by.find(m.id + "-" + m.version + "/mods/" + i->path);
            if (progress.stop) { r = {Error::Stopped}; break; }
            if (!good || e == by.end() || !zip::Unpack(view, (size_t)m.zipSize, *e->second, &b) || HashOf(b.data(), b.size()) != i->hash) { r = {Error::Damaged, Wide(m.zipName)}; break; }
            if (!WriteAll(Work() + L"\\" + Wide(i->hash), b.data(), b.size())) { r = {Error::Files, Work()}; break; }
        }
        if (view) UnmapViewOfFile(view);
        if (map) CloseHandle(map);
        f.Close();
        if (r) DeleteFileW(at.c_str());
        return r;
    }
};

} // namespace core
