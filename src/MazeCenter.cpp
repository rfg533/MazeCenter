// Maze Center: installs, updates and repairs the Maze mods for GTA VI.
#include "Core.h"
#include "Words.h"
#include "Version.h"
#include <windowsx.h>
#include <commctrl.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <memory>
#include <thread>
using std::max;
using std::min;
#include <gdiplus.h>
#pragma comment(lib, "bcrypt")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "gdiplus")
#pragma comment(lib, "ole32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "shlwapi")
#pragma comment(lib, "user32")
#pragma comment(lib, "version")
#pragma comment(lib, "winhttp")
#pragma comment(lib, "advapi32")
namespace g = Gdiplus;
using namespace core;

constexpr const char* VERSION = MAZE_VERSION;
constexpr int W = 960, H = 812, LIST = 212, ROW = 92, DONE = WM_APP + 1;

// ---- Words ----
static int g_language = ENGLISH;
static const char* const CODES[LANGUAGES] = {"en", "pl", "de", "fr", "es", "pt"};
static const wchar_t* const NAMES[LANGUAGES] = {L"English", L"Polski", L"Deutsch", L"Fran\u00e7ais", L"Espa\u00f1ol", L"Portugu\u00eas"};
static const wchar_t* Say(const wchar_t* english, const wchar_t* polish) {
    if (g_language == POLISH) return polish;
    if (g_language > POLISH) for (const Word& w : WORDS) if (!wcscmp(w.english, english)) return w.text[g_language - 2];
    return english;
}
#define T(en, pl) Say(L##en, L##pl)

struct About { const char* id; const wchar_t *en, *pl; int picture; };
static const About ABOUT[] = {
    {"MazeSpeedworks", L"Engines, handling and armour in the workshop", L"Silniki, prowadzenie, pancerz i koła w warsztacie", 201},
    {"MazeEngines", L"The engine you swap is the engine you see", L"Modele silników pod maską", 202},
    {"MazeWheels", L"43 new rims for the workshop", L"43 nowe felgi do warsztatu", 203},
    {"MazeExhausts", L"22 new exhausts for the workshop", L"22 nowe wydechy do warsztatu", 204},
    {"MazeDyno", L"A dyno on your in-game phone", L"Hamownia w telefonie w grze", 205},
};

// ---- State. The window owns it; a job works on Center and hands its result over. ----
struct View { // what the window shows, made by a job
    Launcher launcher;
    std::vector<Status> status;
    Change::Last last;
    bool ready = false, offline = false;
};
struct Finished { View view; std::wstring text; bool good = true; bool restart = false; std::string open; Result problem; };

static HWND g_window;
static Center g_center;
static View g_view;
static std::vector<bool> g_ticked;
static std::thread g_job;
static bool g_busy = true, g_closing = false, g_good = true;
static std::wstring g_text;
static std::string g_problem; // the last thing that went wrong, in English, for a report
static Path g_launcherChoice;
static float g_scale = 1;
struct Zone { g::RectF r; int id; };
static std::vector<Zone> g_zones;
static int g_hot = 0, g_down = 0, g_focus = 0;
static std::map<int, std::unique_ptr<g::Image>> g_pictures;
enum : int { MAIN = 1, CHANGE, LANGUAGE, UNDO, LOGS, STOP, SELF, LOADER, REPORT, TICK = 100, REMOVE = 200, REPAIR = 300 };

static Path Settings() { return g_center.data + L"\\settings.txt"; }
static void SaveSettings() { const std::string t = std::string("language=") + CODES[g_language] + "\nlauncher=" + Utf8(g_launcherChoice) + "\n"; WriteAll(Settings(), t.data(), t.size()); }
static void LoadSettings() {
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_POLISH: g_language = POLISH; break;
    case LANG_GERMAN: g_language = GERMAN; break;
    case LANG_FRENCH: g_language = FRENCH; break;
    case LANG_SPANISH: g_language = SPANISH; break;
    case LANG_PORTUGUESE: g_language = PORTUGUESE; break;
    }
    std::string t;
    if (!ReadAll(Settings(), &t)) return;
    for (const auto& l : Split(t, '\n')) {
        for (int i = 0; i < LANGUAGES; i++) if (l == std::string("language=") + CODES[i]) g_language = i;
        if (l.rfind("launcher=", 0) == 0) g_launcherChoice = Wide(l.substr(9));
    }
}

// ---- Jobs ----
static std::wstring Say(const Result& r) {
    const std::wstring& d = r.detail;
    switch (r.error) {
    case Error::None: return {};
    case Error::Stopped: return T("Stopped. Nothing in your mods was changed. Next time the download goes on from here.", "Zatrzymane. W modach nic się nie zmieniło. Następnym razem pobieranie ruszy od tego miejsca.");
    case Error::Running: return T("Close the game first. This program is still running: ", "Najpierw zamknij grę. Działa jeszcze program: ") + d;
    case Error::NoVise: return d + T(" needs VISE, which isn't in this launcher.", " wymaga VISE, a w tym launcherze go nie ma.");
    case Error::NoLoader: return T("There is no launcher I know in this folder. Choose the one with the program that runs the game.", "W tym folderze nie ma launchera, który znam. Wskaż folder z programem, który uruchamia grę.");
    case Error::Internet: return T("The download failed. Check your internet connection and try again. It goes on from here.", "Pobieranie się nie udało. Sprawdź internet i spróbuj jeszcze raz. Ruszy od tego miejsca.");
    case Error::Damaged: return T("A downloaded file is damaged, so it wasn't installed: ", "Pobrany plik jest uszkodzony, więc go nie zainstalowałem: ") + d;
    case Error::Space: return T("There isn't enough free space on the disk. Needed in MB: ", "Za mało wolnego miejsca na dysku. Potrzeba MB: ") + d;
    case Error::Files: return T("A file couldn't be changed, so everything was put back: ", "Nie dało się zmienić pliku, więc wszystko wróciło na miejsce: ") + NameOf(d);
    case Error::Setup: return T("VISE's own installer stopped, so everything was put back. ", "Instalator VISE przerwał pracę, więc wszystko wróciło na miejsce. ") + d;
    case Error::Long: return T("The path to this launcher is too long for Windows. Move the launcher to a shorter one, such as C:\\Games.", "Ścieżka do tego launchera jest za długa dla Windowsa. Przenieś launcher do krótszej, np. C:\\Gry.");
    case Error::Undo: return T("Some files couldn't be put back. Close the game and all launchers, then start Maze Center again.", "Części plików nie dało się przywrócić. Zamknij grę i launchery, a potem uruchom Maze Center jeszcze raz.");
    }
    return {};
}
static View MakeView(bool offline) {
    View v;
    v.launcher = g_center.launcher, v.ready = !g_center.catalog.mods.empty(), v.offline = offline;
    for (const Mod& m : g_center.catalog.mods) v.status.push_back(v.launcher.root.empty() ? Status{} : Check(v.launcher, m));
    v.last = Change::Read(g_center.Backup());
    return v;
}
template <typename F> static void Start(F work) {
    if (g_job.joinable()) g_job.join();
    g_busy = true, g_center.progress.stop = false, g_center.progress.done = 0, g_center.progress.all = 0, g_center.stage = 1;
    g_text.clear(), g_good = true;
    SetTimer(g_window, 1, 100, nullptr), InvalidateRect(g_window, nullptr, FALSE);
    g_job = std::thread([work] { auto* f = new Finished; work(*f); PostMessageW(g_window, DONE, 0, (LPARAM)f); });
}
static void Look() {
    Start([choice = g_launcherChoice](Finished& f) {
        const bool repaired = g_center.Recover();
        Launcher l;
        if (!choice.empty()) l = core::Look(choice);
        if (!l.Works() && l.runner.empty()) { const auto all = FindLaunchers(); if (!all.empty()) l = all[0]; } // a folder the player chose is never swapped for another
#ifdef MAZE_TEST
        if (!choice.empty() && _wcsicmp(l.root.c_str(), choice.c_str())) l = {}; // a test never leaves its own folder
#endif
        g_center.launcher = l;
        bool offline = false;
        if (!LoadCatalog(g_center.data, &g_center.catalog, &offline)) f.good = false, f.problem = {Error::Internet, L"catalogue"}, f.text = T("The list of mods couldn't be loaded. Check your internet connection and start Maze Center again.", "Nie udało się pobrać listy modów. Sprawdź internet i uruchom Maze Center jeszcze raz.");
        else if (repaired) f.text = T("The last change was cut off, so the old files were put back.", "Ostatnia zmiana została przerwana, więc stare pliki wróciły na miejsce.");
        f.view = MakeView(offline);
    });
}

static std::wstring Size(int64_t b) {
    wchar_t t[40];
    if (b >= 10 << 20) swprintf(t, 40, L"%lld MB", (long long)(b >> 20));
    else swprintf(t, 40, L"%.1f MB", b / 1048576.0);
    if (g_language != ENGLISH) for (wchar_t& c : t) if (c == L'.') c = L',';
    return t;
}
static bool CanHave(const Mod& m) { return g_view.launcher.Works() && (!m.needsVise || g_view.launcher.hasVise); }
static int IndexOf(const std::string& id) { const auto& m = g_center.catalog.mods; for (size_t i = 0; i < m.size(); i++) if (m[i].id == id) return (int)i; return -1; }
static void Preselect() {
    const auto& mods = g_center.catalog.mods;
    bool any = false;
    for (const Status& s : g_view.status) any |= s.state != State::None;
    g_ticked.assign(mods.size(), false);
    // First visit: everything. Later only what needs an update or a repair.
    for (size_t i = 0; i < mods.size() && i < g_view.status.size(); i++) g_ticked[i] = CanHave(mods[i]) && (any ? g_view.status[i].state != State::None && g_view.status[i].state != State::Good && g_view.status[i].state != State::Newer : true);
}
struct Plan { std::vector<std::string> ids; int fresh = 0, other = 0; int64_t load = 0; };
static Plan MakePlan() {
    Plan p;
    const auto& mods = g_center.catalog.mods;
    for (size_t i = 0; i < mods.size() && i < g_ticked.size(); i++) if (g_ticked[i]) {
        p.ids.push_back(mods[i].id), p.load += min(mods[i].zipSize, mods[i].size);
        (g_view.status[i].state == State::None ? p.fresh : p.other)++;
    }
    return p;
}

static void InstallNow(std::vector<std::string> ids) {
    Start([ids](Finished& f) {
        const Result r = g_center.Install(ids);
        f.good = bool(r), f.problem = r, f.text = r ? T("Done. Start the game and have fun.", "Gotowe. Uruchom grę i baw się dobrze.") : Say(r);
        f.view = MakeView(g_view.offline);
    });
}
static bool Ask(const std::wstring& title, const std::wstring& text, const wchar_t* yes) {
#ifdef MAZE_TEST
    if (!Env(L"MAZE_YES").empty()) return true;
#endif
    TASKDIALOG_BUTTON b[] = {{IDOK, yes}, {IDCANCEL, T("Cancel", "Anuluj")}};
    TASKDIALOGCONFIG c{sizeof(c)};
    c.hwndParent = g_window, c.pszWindowTitle = L"Maze Center", c.pszMainInstruction = title.c_str(), c.pszContent = text.c_str(), c.pButtons = b, c.cButtons = 2, c.nDefaultButton = IDCANCEL, c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    int got = 0;
    return SUCCEEDED(TaskDialogIndirect(&c, &got, nullptr, nullptr)) && got == IDOK;
}
// ViceHook or VISE for a launcher that has neither. 0 when the player changed their mind.
static int AskWhich() {
#ifdef MAZE_TEST
    if (!Env(L"MAZE_YES").empty()) return _wtoi(Env(L"MAZE_YES").c_str());
#endif
    const auto& all = g_center.catalog.loaders;
    const std::wstring vise = L"VISE " + Wide(all.at("vise").version) + T("\nWorks with all five Maze mods. Author on GitHub: letilav0", "\nDziała ze wszystkimi pięcioma modami Maze. Autor na GitHubie: letilav0"),
                       hook = all.count("vicehook") ? L"ViceHook " + Wide(all.at("vicehook").version) + T("\nEnough for Maze Speedworks and Maze Dyno only. Author on GitHub: 0x000NULL", "\nWystarczy tylko do Maze Speedworks i Maze Dyno. Autor na GitHubie: 0x000NULL") : L"";
    // Windows would write its own Cancel button in its own language, so ours is one of the links
    std::vector<TASKDIALOG_BUTTON> b{{101, vise.c_str()}};
    if (!hook.empty() && TakesHook(g_view.launcher)) b.push_back({102, hook.c_str()});
    b.push_back({IDCANCEL, T("Not now", "Nie teraz")});
    TASKDIALOGCONFIG c{sizeof(c)};
    c.hwndParent = g_window, c.pszWindowTitle = L"Maze Center", c.pszMainInstruction = T("Which one do you want?", "Co zainstalować?"), c.pszContent = T("Mods need one of these to work. It is downloaded from its author's GitHub and checked. You can take the change back.", "Mody potrzebują jednego z nich, żeby działać. Pobiorę go z GitHuba autora i sprawdzę. Zmianę można cofnąć.");
    c.pButtons = b.data(), c.cButtons = (UINT)b.size(), c.nDefaultButton = 101, c.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    int got = 0;
    return SUCCEEDED(TaskDialogIndirect(&c, &got, nullptr, nullptr)) && got > 100 ? got - 100 : 0;
}
static void LoaderNow() {
    const Launcher& l = g_view.launcher;
    auto ids = Offers(l, g_center.catalog);
    if (!l.Works()) {
        const int n = AskWhich();
        if (!n) return;
        ids = {n == 2 ? "vicehook" : "vise"};
    } else {
        std::wstring what, by;
        for (const auto& id : ids) {
            const bool vise = id == "vise";
            const std::string& had = vise ? l.vise : l.hook;
            what += (vise ? L"VISE " : L"ViceHook ") + (had.empty() ? L"" : Wide(had) + L" \u2192 ") + Wide(g_center.catalog.loaders[id].version) + (vise ? T(" by letilav0", ", autor: letilav0") : T(" by 0x000NULL", ", autor: 0x000NULL")) + L"\n";
        }
        if (!Ask(l.hasVise ? T("Update the mod loader?", "Zaktualizować?") : T("Install VISE?", "Zainstalować VISE?"), what + T("\nIt is downloaded from its author's GitHub and checked. Your mods, menu and settings stay, and you can take the change back.", "\nPobiorę to z GitHuba autora i sprawdzę. Twoje mody, menu i ustawienia zostaną, a zmianę można cofnąć."), l.hasVise ? T("Update", "Zaktualizuj") : T("Install", "Zainstaluj"))) return;
    }
    Start([ids](Finished& f) {
        const Result r = g_center.Setup(ids);
        f.good = bool(r), f.problem = r, f.text = r ? T("Done. Now you can choose your mods.", "Gotowe. Teraz możesz wybrać mody.") : Say(r);
        f.view = MakeView(g_view.offline);
    });
}
static void RemoveNow(int i) {
    const Mod& m = g_center.catalog.mods[i];
    const bool parts = m.id == "MazeWheels" || m.id == "MazeExhausts" || m.id == "MazeSpeedworks";
    if (!Ask(T("Remove ", "Usunąć ") + Wide(m.name) + L"?",
             parts ? T("Cars that still have its parts can look wrong afterwards. Fit the game's own parts first and save. Your settings are kept, and you can take this back.", "Auta z częściami z tego moda mogą potem źle wyglądać. Najpierw załóż w grze zwykłe części i zapisz grę. Ustawienia zostaną, a usunięcie można cofnąć.")
                   : T("Your settings and results are kept, and you can take this back.", "Ustawienia i wyniki zostaną, a usunięcie można cofnąć."), T("Remove", "Usuń"))) return;
    Start([id = m.id, name = m.name](Finished& f) {
        const Result r = g_center.Remove(id);
        f.good = bool(r), f.problem = r, f.text = r ? Wide(name) + T(" is removed.", ": usunięto.") : Say(r);
        f.view = MakeView(g_view.offline);
    });
}
static void UndoNow() {
    std::wstring what = g_view.last.what.size() > 2 ? g_view.last.what.substr(2) : L"";
    const bool removed = !g_view.last.what.empty() && g_view.last.what[0] == L'-';
    if (!Ask(T("Take back the last change?", "Cofnąć ostatnią zmianę?"), (removed ? T("This brings back: ", "Wróci: ") : T("The files from before this installation come back: ", "Wrócą pliki sprzed tej instalacji: ")) + what, T("Take back", "Cofnij"))) return;
    Start([](Finished& f) {
        const Result r = g_center.Undo();
        f.good = bool(r), f.problem = r, f.text = r ? T("The last change was taken back.", "Ostatnia zmiana cofnięta.") : Say(r);
        if (r) g_center.launcher = core::Look(g_center.launcher.root); // it may have been ViceHook or VISE
        f.view = MakeView(g_view.offline);
    });
}
static void LogsNow() {
    PWSTR desk = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) return;
    const Path to = Path(desk) + L"\\MazeCenter-logs.zip";
    CoTaskMemFree(desk);
    Start([to](Finished& f) {
        g_center.stage = 3;
        f.good = g_center.PackLogs(to);
        f.text = f.good ? T("The logs are on your desktop: MazeCenter-logs.zip. Add this file to your report.", "Logi są na pulpicie: MazeCenter-logs.zip. Dodaj ten plik do zgłoszenia.") : T("The logs couldn't be saved.", "Nie udało się zapisać logów.");
        f.view = MakeView(g_view.offline);
    });
}
static void ReportNow() {
    if (!Ask(T("Report a problem", "Zgłoś problem"), T("Your browser opens a report on GitHub that is filled in already, and the logs are saved on your desktop. Nothing is sent until you press the button there. You need a GitHub account.", "Przeglądarka otworzy gotowe zgłoszenie na GitHubie, a logi zapiszą się na pulpicie. Nic nie zostanie wysłane, dopóki nie klikniesz tam przycisku. Potrzebne jest konto na GitHubie."), T("Open the report", "Otwórz zgłoszenie"))) return;
    PWSTR desk = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) return;
    Path to = Path(desk) + L"\\MazeCenter-logs.zip";
    CoTaskMemFree(desk);
#ifdef MAZE_TEST
    if (!Env(L"MAZE_SHOT").empty()) to = Env(L"MAZE_SHOT") + L".zip";
#endif
    Start([to, problem = g_problem](Finished& f) {
        g_center.stage = 3;
        const bool packed = g_center.PackLogs(to, problem);
        f.open = g_center.ReportUrl(VERSION, problem);
        f.text = packed ? T("The report is open in your browser. Write what happened, drag MazeCenter-logs.zip from your desktop there and send it.", "Zgłoszenie jest otwarte w przeglądarce. Napisz, co się stało, przeciągnij tam MazeCenter-logs.zip z pulpitu i wyślij.") : T("The report is open in your browser, but the logs couldn't be saved.", "Zgłoszenie jest otwarte w przeglądarce, ale nie udało się zapisać logów.");
        f.view = MakeView(g_view.offline);
    });
}
static Path OwnFile() { wchar_t b[2048]; return Path(b, GetModuleFileNameW(nullptr, b, 2048)); }
static void UpdateSelf() {
    Start([](Finished& f) {
        const Catalog& c = g_center.catalog;
        const Path fresh = g_center.data + L"\\MazeCenter.new", me = OwnFile(), old = me + L".old";
        DeleteFileW(fresh.c_str());
        g_center.stage = 2, g_center.progress.all = c.size;
        f.good = c.path.rfind("/rfg533/MazeCenter/releases/download/", 0) == 0 && g_fetch(GITHUB, c.path, fresh, c.size, &g_center.progress) && HashFile(fresh) == c.hash;
        g_center.stage = 3;
        if (f.good) {
            DeleteFileW(old.c_str());
            f.good = MoveFileExW(me.c_str(), old.c_str(), MOVEFILE_COPY_ALLOWED);
            if (f.good && !MoveFileExW(fresh.c_str(), me.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) DeleteFileW(me.c_str()), MoveFileW(old.c_str(), me.c_str()), f.good = false;
        }
        f.restart = f.good;
        if (!f.good) f.problem = {Error::Files, L"self-update"}, f.text = T("Maze Center couldn't update itself. You can download it from GitHub.", "Maze Center nie zdołał się zaktualizować. Możesz go pobrać z GitHuba.");
        f.view = MakeView(g_view.offline);
    });
}
static void ChooseFolder() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM), d->SetTitle(T("Choose your launcher's folder", "Wskaż folder launchera"));
    IShellItem* i = nullptr;
    PWSTR p = nullptr;
    if (SUCCEEDED(d->Show(g_window)) && SUCCEEDED(d->GetResult(&i)) && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
        if (const Launcher l = core::Look(p); l.Works() || !l.runner.empty()) g_launcherChoice = l.root, SaveSettings(), ::Look();
        else g_good = false, g_text = Say({Error::NoLoader}), InvalidateRect(g_window, nullptr, FALSE);
        CoTaskMemFree(p);
    }
    if (i) i->Release();
    d->Release();
}

static bool Enabled(int id) {
    if (id == LANGUAGE) return true;
    if (g_busy) return id == STOP && g_center.stage != 3 && !g_center.progress.stop;
    if (id == MAIN) return !MakePlan().ids.empty();
    if (id == LOADER) return g_view.launcher.Works() ? !Offers(g_view.launcher, g_center.catalog).empty() : !g_view.launcher.runner.empty() && g_center.catalog.loaders.count("vise");
    if (id == SELF) return Compare(g_center.catalog.version, VERSION) > 0;
    return true;
}
static void Press(int id) {
    if (!Enabled(id)) return;
    const auto& mods = g_center.catalog.mods;
    if (id == MAIN) InstallNow(MakePlan().ids);
    else if (id == STOP) g_center.progress.stop = true;
    else if (id == CHANGE) ChooseFolder();
    else if (id == LANGUAGE) g_language = (g_language + 1) % LANGUAGES, g_text.clear(), SaveSettings();
    else if (id == LOADER) LoaderNow();
    else if (id == UNDO) UndoNow();
    else if (id == LOGS) LogsNow();
    else if (id == REPORT) ReportNow();
    else if (id == SELF) UpdateSelf();
    else if (id >= REPAIR) InstallNow({mods[id - REPAIR].id});
    else if (id >= REMOVE) RemoveNow(id - REMOVE);
    else if (id >= TICK) {
        const int i = id - TICK;
        g_ticked[i] = !g_ticked[i];
        // An add-on that needs another mod brings it along, and goes when that one goes.
        if (const int n = IndexOf(mods[i].needs); g_ticked[i] && n >= 0 && g_view.status[n].state == State::None) g_ticked[n] = true;
        if (!g_ticked[i] && g_view.status[i].state == State::None) for (size_t k = 0; k < mods.size(); k++) if (mods[k].needs == mods[i].id) g_ticked[k] = false;
        g_text.clear();
    }
    InvalidateRect(g_window, nullptr, FALSE);
}

// ---- Drawing ----
static const g::Color BACK(255, 27, 18, 48), CARD(255, 42, 28, 71), CARD_HOT(255, 54, 36, 92), LINE(255, 78, 56, 122), PINK(255, 255, 79, 180), CYAN(255, 95, 247, 236), TEAL(255, 18, 165, 163), WHITE(255, 250, 244, 255), SOFT(255, 200, 182, 220), ORANGE(255, 255, 178, 84);

static void Round(g::GraphicsPath& p, const g::RectF& r, float a) {
    const float d = a * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90), p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90), p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90), p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90), p.CloseFigure();
}
static void Fill(g::Graphics& c, const g::RectF& r, float a, const g::Color& k) { g::GraphicsPath p; Round(p, r, a); g::SolidBrush b(k); c.FillPath(&b, &p); }
static void Stroke(g::Graphics& c, const g::RectF& r, float a, const g::Color& k, float w = 1) { g::GraphicsPath p; Round(p, r, a); g::Pen b(k, w); c.DrawPath(&b, &p); }
enum Align { LEFT, CENTER, RIGHT };
static void Text(g::Graphics& c, const std::wstring& t, const g::RectF& r, float size, const g::Color& k, bool bold = false, Align a = LEFT, bool wrap = false) {
    static const bool own = [] { g::FontFamily f(L"Bahnschrift SemiBold"); return f.IsAvailable() != 0; }();
    const g::Font f(own ? bold ? L"Bahnschrift SemiBold" : L"Bahnschrift" : bold ? L"Segoe UI Semibold" : L"Segoe UI", size, g::FontStyleRegular, g::UnitPixel);
    g::StringFormat s(g::StringFormat::GenericTypographic());
    s.SetAlignment(a == LEFT ? g::StringAlignmentNear : a == CENTER ? g::StringAlignmentCenter : g::StringAlignmentFar), s.SetLineAlignment(g::StringAlignmentCenter), s.SetTrimming(g::StringTrimmingEllipsisCharacter);
    s.SetFormatFlags(wrap ? 0 : g::StringFormatFlagsNoWrap);
    const g::SolidBrush b(k);
    c.DrawString(t.c_str(), (int)t.size(), &f, r, &s, &b);
}
static g::Image* Picture(int id) {
    auto& p = g_pictures[id];
    if (!p) {
        const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
        IStream* s = r ? SHCreateMemStream((const BYTE*)LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r)) : nullptr;
        if (s) p.reset(g::Image::FromStream(s)), s->Release();
    }
    return p.get();
}
static void Button(g::Graphics& c, const g::RectF& r, int id, const std::wstring& t, const g::Color& k, float size = 14, bool full = false) {
    const bool on = Enabled(id), hot = on && g_hot == id;
    if (full) Fill(c, r, 8, !on ? CARD : hot ? g::Color(255, min(k.GetR() + 14, 255), min(k.GetG() + 14, 255), min(k.GetB() + 14, 255)) : k);
    else { if (hot) Fill(c, r, 6, CARD_HOT); Stroke(c, r, 6, on ? k : LINE); }
    if (g_focus == id) Stroke(c, g::RectF(r.X - 3, r.Y - 3, r.Width + 6, r.Height + 6), full ? 11.f : 9.f, WHITE, 1.5f);
    Text(c, t, r, size, on ? WHITE : g::Color(255, 140, 122, 165), full, CENTER);
    g_zones.push_back({r, id});
}

static void Row(g::Graphics& c, size_t i) {
    const Mod& m = g_center.catalog.mods[i];
    const Status& s = g_view.status[i];
    const float y = (float)(LIST + (int)i * ROW);
    const g::RectF card(24, y, W - 48, ROW - 10);
    const bool can = CanHave(m), ticked = can && g_ticked[i], good = s.state == State::Good || s.state == State::Newer;
    Fill(c, card, 10, !g_busy && g_hot == TICK + (int)i ? CARD_HOT : CARD);
    if (ticked) Stroke(c, card, 10, PINK, 1.5f);
    // the box
    const g::RectF box(40, y + 28, 26, 26);
    if (good) Text(c, L"\u2713", box, 24, CYAN, true, CENTER);
    else if (can) {
        if (ticked) Fill(c, box, 6, PINK), Text(c, L"\u2713", g::RectF(box.X, box.Y + 2, 26, 26), 19, WHITE, true, CENTER);
        else Stroke(c, box, 6, SOFT, 1.5f);
        if (!g_busy) g_zones.push_back({card, TICK + (int)i});
        if (g_focus == TICK + (int)i) Stroke(c, g::RectF(box.X - 4, box.Y - 4, 34, 34), 9, WHITE, 1.5f);
    }
    const About* a = nullptr;
    for (const About& x : ABOUT) if (m.id == x.id) a = &x;
    if (a) if (g::Image* p = Picture(a->picture)) { g::GraphicsPath clip; Round(clip, g::RectF(82, y + 8, 117, 66), 7); c.SetClip(&clip); c.DrawImage(p, g::RectF(81, y + 7, 119, 68)); c.ResetClip(); }
    Text(c, Wide(m.name), g::RectF(216, y + 12, 330, 28), 21, WHITE, true);
    Text(c, a ? Say(a->en, a->pl) : L"", g::RectF(216, y + 42, 400, 24), 15, SOFT);

    std::wstring one, two;
    g::Color k = SOFT;
    const std::wstring v = Wide(m.version), had = Wide(s.version);
    switch (s.state) {
    case State::None: one = T("Not installed", "Niezainstalowany"), two = v + L", " + Size(m.zipSize); break;
    case State::Good: one = T("Up to date", "Aktualny"), two = v, k = CYAN; break;
    case State::Old: one = T("Update", "Aktualizacja"), two = had + L" \u2192 " + v, k = PINK; break;
    case State::Broken: one = T("Files missing", "Brakuje plików"), two = std::to_wstring(s.bad) + T(" to repair", " do naprawy"), k = ORANGE; break;
    case State::Misplaced: one = T("Wrong folder", "Zły folder"), two = T("will be moved", "zostanie przeniesiony"), k = ORANGE; break;
    case State::Newer: one = T("Newer than on the list", "Nowszy niż na liście"), two = had, k = CYAN; break;
    case State::Unknown: one = T("Unknown version", "Nieznana wersja"), two = T("will become ", "zmieni się na ") + v, k = ORANGE; break;
    }
    if (!can && g_view.launcher.Works()) one = T("Needs VISE", "Wymaga VISE"), two = L"", k = ORANGE;
    const bool there = s.state != State::None;
    const float right = there ? 716.f : 916.f;
    Text(c, one, g::RectF(right - 230, y + 13, 230, 26), 16, k, true, RIGHT), Text(c, two, g::RectF(right - 230, y + 42, 230, 24), 14, SOFT, false, RIGHT);
    if (there) {
        Button(c, g::RectF(736, y + 25, 84, 32), REPAIR + (int)i, T("Repair", "Napraw"), LINE);
        Button(c, g::RectF(830, y + 25, 84, 32), REMOVE + (int)i, T("Remove", "Usuń"), LINE);
    }
}

// Without the name of the Windows account, for screenshots.
static Path Shown(const Path& p) {
    const Path local = Env(L"LOCALAPPDATA");
    return !local.empty() && Under(p, local) ? L"%LOCALAPPDATA%" + p.substr(local.size()) : p;
}
static void Draw(g::Graphics& c) {
    g_zones.clear();
    c.SetSmoothingMode(g::SmoothingModeAntiAlias), c.SetInterpolationMode(g::InterpolationModeHighQualityBicubic), c.SetTextRenderingHint(g::TextRenderingHintAntiAliasGridFit), c.SetPixelOffsetMode(g::PixelOffsetModeHighQuality);
    c.Clear(BACK);
    if (g::Image* p = Picture(200)) c.DrawImage(p, g::RectF(0, 0, W, 132));
    Button(c, g::RectF(W - 112, 14, 88, 30), LANGUAGE, NAMES[g_language], SOFT, 13);

    const Launcher& l = g_view.launcher;
    const g::RectF bar(24, 146, W - 48, 52);
    Fill(c, bar, 10, CARD);
    if (l.Works()) {
        std::wstring what;
        if (l.hookInMods) what = L"ViceHook " + Wide(l.hook);
        if (l.hasVise) what += (what.empty() ? L"" : L"   ") + (L"VISE " + Wide(l.vise));
        Text(c, l.name, g::RectF(40, 149, 330, 26), 17, WHITE, true), Text(c, Shown(l.root), g::RectF(40, 172, 480, 20), 12.5f, SOFT);
        const auto offers = g_busy ? std::vector<std::string>{} : Offers(l, g_center.catalog);
        const float room = offers.empty() ? 0.f : 146.f;
        Text(c, what, g::RectF(540 - room, 149, 240, offers.empty() ? 46.f : 26.f), 15, CYAN, false, RIGHT);
        if (!offers.empty()) Button(c, g::RectF(650, 156, 134, 32), LOADER, !l.hasVise ? T("Install VISE", "Zainstaluj VISE") : offers.size() > 1 ? T("Update both", "Aktualizuj oba") : offers[0] == "vise" ? T("Update VISE", "Aktualizuj VISE") : T("Update ViceHook", "Aktualizuj ViceHook"), CYAN, 13);
    } else if (!l.runner.empty()) {
        Text(c, l.name, g::RectF(40, 149, 330, 26), 17, WHITE, true), Text(c, g_busy ? Shown(l.root) : T("Mods need ViceHook or VISE, and neither is here yet", "Mody potrzebują ViceHooka albo VISE, a tu nie ma jeszcze żadnego"), g::RectF(40, 172, 480, 20), 13, g_busy ? SOFT : ORANGE);
        if (!g_busy && g_view.ready && g_center.catalog.loaders.count("vise")) Button(c, g::RectF(560, 156, 224, 32), LOADER, T("Install ViceHook or VISE", "Zainstaluj ViceHook lub VISE"), PINK, 14, true);
    } else if (!g_busy) {
        Text(c, T("No launcher found. Choose the folder it is in.", "Nie znalazłem launchera. Wskaż jego folder."), g::RectF(40, 154, 700, 36), 17, ORANGE, true);
    } else Text(c, T("Looking for your launcher...", "Szukam launchera..."), g::RectF(40, 154, 520, 36), 17, SOFT);
    if (!g_busy || g_view.ready) Button(c, g::RectF(796, 156, 124, 32), CHANGE, T("Change folder", "Zmień folder"), LINE);

    if (g_view.ready) for (size_t i = 0; i < g_center.catalog.mods.size() && i < g_view.status.size() && i < 5; i++) Row(c, i);

    // the bottom: news, progress, the big button
    const float y = (float)(LIST + 5 * ROW);
    const Plan p = MakePlan();
    const int64_t done = g_center.progress.done, all = g_center.progress.all;
    if (g_busy) {
        const int stage = g_center.stage;
        std::wstring t = stage == 2 ? T("Downloading ", "Pobieram ") + Size(done) + L" / " + Size(all) : stage == 3 ? T("Installing...", "Instaluję...") : T("Checking files...", "Sprawdzam pliki...");
        if (g_center.progress.stop) t = T("Stopping...", "Zatrzymuję...");
        Text(c, t, g::RectF(24, y, 600, 24), 15, SOFT);
        const g::RectF rail(24, y + 28, W - 48, 10);
        Fill(c, rail, 5, CARD);
        const float part = stage == 3 ? 1.f : all ? min(1.f, (float)done / all) : 0;
        if (part > .012f) Fill(c, g::RectF(rail.X, rail.Y, rail.Width * part, 10), 5, PINK);
    } else {
        std::wstring t = g_text;
        g::Color k = g_good ? CYAN : ORANGE;
        if (t.empty() && g_view.offline) t = T("No connection to GitHub. This is the list from last time.", "Brak połączenia z GitHubem. To lista z poprzedniego razu."), k = ORANGE;
        if (t.empty() && l.Works() && !l.hasVise) t = T("Without VISE you can install Maze Speedworks and Maze Dyno. The other three need it.", "Bez VISE możesz mieć Maze Speedworks i Maze Dyno. Pozostałe trzy go wymagają."), k = SOFT;
        if (t.empty() && p.fresh + p.other) t = T("Close the game before you start. The old files are kept, so you can take the change back.", "Zanim zaczniesz, zamknij grę. Stare pliki zostaną zachowane, więc zmianę można cofnąć."), k = SOFT;
        Text(c, t, g::RectF(24, y - 2, W - 48, 42), 15, k, false, LEFT, true);
    }
    const g::RectF big(W - 24 - 372, y + 50, 372, 54);
    if (g_busy) Button(c, big, STOP, g_center.stage == 3 ? T("Please wait", "Chwila...") : T("Stop", "Zatrzymaj"), LINE, 19, true);
    else {
        std::wstring t = T("Everything is up to date", "Wszystko aktualne");
        bool left = false;
        for (const Status& s : g_view.status) left |= s.state == State::None;
        const std::wstring n = std::to_wstring(p.fresh + p.other);
        if (p.fresh && !p.other) t = T("Install ", "Zainstaluj ") + n + L"  (" + Size(p.load) + L")";
        else if (p.other && !p.fresh) t = T("Update ", "Zaktualizuj ") + n;
        else if (p.fresh) t = T("Install and update ", "Instaluj i aktualizuj ") + n;
        else if (left) t = T("Choose mods from the list", "Zaznacz mody na liście");
        if (!l.Works()) t = l.runner.empty() ? T("Choose the folder first", "Najpierw wskaż folder") : T("First ViceHook or VISE", "Najpierw ViceHook lub VISE");
        Button(c, big, MAIN, t, PINK, 19, true);
    }
    const bool back = g_view.last.there && g_view.last.finished;
    if (back) Button(c, g::RectF(24, y + 58, 160, 38), UNDO, T("Undo last change", "Cofnij zmianę"), LINE);
    float x = back ? 194.f : 24.f;
    if (l.Works() && g_view.ready) Button(c, g::RectF(x, y + 58, 126, 38), LOGS, T("Pack logs", "Spakuj logi"), LINE), x += 136;
    // it stands out after something went wrong
    if (!g_busy) Button(c, g::RectF(x, y + 58, 160, 38), REPORT, T("Report a problem", "Zgłoś problem"), g_good ? LINE : ORANGE);
    if (!g_busy && Compare(g_center.catalog.version, VERSION) > 0) Button(c, g::RectF(W - 308, 14, 206, 30), SELF, T("New Maze Center ", "Nowy Maze Center ") + Wide(g_center.catalog.version), PINK, 13, true);
    Text(c, L"Maze Center " + Wide(VERSION) + L"  \u00B7  maze179", g::RectF(W - 324, 132 - 24, 300, 18), 12, SOFT, false, RIGHT);
}
static void Paint(HDC to, int w, int h) {
    g::Bitmap b(w, h, PixelFormat32bppPARGB);
    g::Graphics c(&b);
    c.ScaleTransform(g_scale, g_scale);
    Draw(c);
    g::Graphics(to).DrawImage(&b, 0, 0, w, h);
}

static int At(LPARAM p) {
    const float x = GET_X_LPARAM(p) / g_scale, y = GET_Y_LPARAM(p) / g_scale;
    for (size_t i = g_zones.size(); i--;) if (g_zones[i].r.Contains(x, y)) return Enabled(g_zones[i].id) ? g_zones[i].id : 0;
    return 0;
}
static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT p;
        const HDC d = BeginPaint(w, &p);
        RECT r;
        GetClientRect(w, &r);
        if (r.right && r.bottom) Paint(d, r.right, r.bottom);
        EndPaint(w, &p);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: if (g_busy) InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, w};
        TrackMouseEvent(&t);
        if (const int n = At(b); n != g_hot) g_hot = n, InvalidateRect(w, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE: g_hot = 0, InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_SETCURSOR: if (LOWORD(b) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, g_hot ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: g_down = At(b), g_focus = 0, SetCapture(w), InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); if (const int n = At(b); n && n == g_down) Press(n); g_down = 0; return 0;
    case WM_KEYDOWN:
        if (a == VK_TAB) {
            std::vector<int> ids;
            for (const Zone& z : g_zones) if (Enabled(z.id)) ids.push_back(z.id);
            if (ids.empty()) return 0;
            const auto at = std::find(ids.begin(), ids.end(), g_focus);
            const int n = (int)ids.size(), now = at == ids.end() ? -1 : (int)(at - ids.begin());
            g_focus = ids[GetKeyState(VK_SHIFT) < 0 ? (max(now, 0) + n - 1) % n : (now + 1) % n];
            InvalidateRect(w, nullptr, FALSE);
        } else if ((a == VK_SPACE || a == VK_RETURN) && g_focus && !(b & 1 << 30)) {
            for (const Zone& z : g_zones) if (z.id == g_focus) { Press(g_focus); break; }
        }
        return 0;
    case WM_DPICHANGED: {
        g_scale = LOWORD(a) / 96.f;
        const RECT* r = (const RECT*)b;
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE: if (LOWORD(b)) g_scale = LOWORD(b) / (float)W, InvalidateRect(w, nullptr, FALSE); return 0;
    case DONE: {
        const std::unique_ptr<Finished> f((Finished*)b);
        if (g_job.joinable()) g_job.join();
        KillTimer(w, 1);
        g_view = f->view, g_text = f->text, g_good = f->good, g_busy = false;
        if (f->problem.error != Error::None && f->problem.error != Error::Stopped) {
            const int was = g_language;
            g_language = ENGLISH, g_problem = Utf8(Say(f->problem)), g_language = was;
        } else if (f->good && f->open.empty()) g_problem.clear();
        if (!f->open.empty()) {
#ifdef MAZE_TEST
            if (!Env(L"MAZE_SHOT").empty()) WriteAll(Env(L"MAZE_SHOT") + L".url", f->open.data(), f->open.size()); else
#endif
            ShellExecuteW(w, L"open", Wide(f->open).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (f->restart) { g_closing = true; ShellExecuteW(nullptr, L"open", OwnFile().c_str(), L"--updated", nullptr, SW_SHOWNORMAL); }
        if (g_closing) { DestroyWindow(w); return 0; }
        Preselect();
        InvalidateRect(w, nullptr, FALSE);
        return 0;
    }
    case WM_QUERYENDSESSION: g_center.progress.stop = true; return TRUE;
    case WM_CLOSE: // a change on the disk is finished first
        if (g_busy) { g_closing = true, g_center.progress.stop = true; return 0; }
        DestroyWindow(w);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}

int WINAPI wWinMain(HINSTANCE me, HINSTANCE, LPWSTR line, int show) {
    // Libraries only from Windows itself, never from the folder this program was downloaded to.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    const bool updated = wcsstr(line, L"--updated") != nullptr;
#ifdef MAZE_TEST
    const std::wstring name = L"MazeCenterTest" + Env(L"MAZE_ONE");
    const wchar_t* ONLY_ONE = name.c_str();
#else
    const wchar_t* ONLY_ONE = L"MazeCenterOnlyOne";
#endif
    HANDLE one = nullptr;
    for (int i = 0; i < (updated ? 50 : 1); i++) { // after an update the old one may still be closing
        one = CreateMutexW(nullptr, FALSE, ONLY_ONE);
        if (GetLastError() != ERROR_ALREADY_EXISTS) break;
        CloseHandle(one), one = nullptr;
        if (updated) Sleep(100);
    }
    if (!one) { if (const HWND w = FindWindowW(L"MazeCenter", nullptr)) ShowWindow(w, SW_RESTORE), SetForegroundWindow(w); return 0; }
    // the old program after an update, which may need a moment to close
    for (int i = 0; i < (updated ? 30 : 1) && !DeleteFileW((OwnFile() + L".old").c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND; i++) Sleep(100);
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    g::GdiplusStartup(&token, &in, nullptr);
    g_center.data = Env(L"LOCALAPPDATA") + L"\\MazeCenter";
    LoadSettings();
#ifdef MAZE_TEST
#include "../test_hooks.h"
#endif
    WNDCLASSEXW c{sizeof(c), CS_DBLCLKS & 0, Proc, 0, 0, me, LoadIconW(me, MAKEINTRESOURCEW(1)), nullptr, nullptr, nullptr, L"MazeCenter", (HICON)LoadImageW(me, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0)};
    RegisterClassExW(&c);
    // as large as the screen allows, never larger than Windows' own scale
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    POINT mouse;
    GetCursorPos(&mouse);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(mouse, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_window = CreateWindowExW(0, c.lpszClassName, L"Maze Center", style, mi.rcWork.left, mi.rcWork.top, 100, 100, nullptr, nullptr, me, nullptr);
    const UINT dpi = GetDpiForWindow(g_window);
    RECT edge{};
    AdjustWindowRectExForDpi(&edge, style, FALSE, 0, dpi);
    const int ew = edge.right - edge.left, eh = edge.bottom - edge.top, sw = mi.rcWork.right - mi.rcWork.left, sh = mi.rcWork.bottom - mi.rcWork.top;
    const float s = min({dpi / 96.f, (float)(sw - ew) / W, (float)(sh - eh) / H});
    const int ww = (int)(W * s) + ew, wh = (int)(H * s) + eh;
    SetWindowPos(g_window, nullptr, mi.rcWork.left + (sw - ww) / 2, mi.rcWork.top + (sh - wh) / 2, ww, wh, SWP_NOZORDER);
#ifdef MAZE_TEST
    if (!shot.empty()) show = SW_SHOWNOACTIVATE, SetWindowPos(g_window, nullptr, -5000, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
#endif
    ShowWindow(g_window, show);
    ::Look();
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) {
        TranslateMessage(&m), DispatchMessageW(&m);
#ifdef MAZE_TEST
        TestStep(shot);
#endif
    }
    if (g_job.joinable()) g_job.join();
    g_pictures.clear();
    g::GdiplusShutdown(token);
    CloseHandle(one);
    return 0;
}
