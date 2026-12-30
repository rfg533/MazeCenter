if (!Env(L"MAZE_DATA").empty()) g_center.data = Env(L"MAZE_DATA");
if (!Env(L"MAZE_LAUNCHER").empty()) g_launcherChoice = Env(L"MAZE_LAUNCHER");
if (!Env(L"MAZE_LANG").empty()) g_polish = Env(L"MAZE_LANG") == L"pl";
const Path cat = Env(L"MAZE_CATALOG").empty() ? Parent(OwnFile()) + L"\\catalog" : Env(L"MAZE_CATALOG");
if (!cat.empty()) g_fetch = [cat](const wchar_t* h, const std::string& p, const Path& to, int64_t n, Progress* pr) {
    if (p.rfind("/rfg533/MazeCenter/releases/", 0) == 0) { if (!Env(L"MAZE_SELF_BAD").empty()) return CopyFileW((cat + L"\\catalog.txt").c_str(), to.c_str(), FALSE) != 0; return CopyFileW(Env(L"MAZE_SELF").c_str(), to.c_str(), FALSE) != 0; }
    if (p.rfind(CATALOG, 0)) return WebFile(h, p, to, n, pr);
    MakeFolders(Parent(to));
    return CopyFileW((cat + L"\\" + Wide(p.substr(strlen(CATALOG)))).c_str(), to.c_str(), FALSE) != 0;
};
const Path shot = Env(L"MAZE_SHOT");
auto TestStep = [](const Path& s) {
    if (s.empty()) return;
    static auto acts = Split(Utf8(Env(L"MAZE_ACT")), ',');
    static size_t at = 0; static bool mid = false, over = false;
    auto save = [&](const Path& f) { RECT r; GetClientRect(g_window, &r); g::Bitmap b(r.right, r.bottom, PixelFormat32bppARGB); { g::Graphics c(&b); c.ScaleTransform(g_scale, g_scale); Draw(c); } CLSID png; CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png); b.Save(f.c_str(), &png); };
    if (g_busy) { if (!mid && g_center.stage == 2 && g_center.progress.done > g_center.progress.all / 3) mid = true, save(s + L"-mid.png"); return; }
    if (over || !g_view.ready) { if (!over && !g_text.empty()) over = true, save(s + L".png"), PostMessageW(g_window, WM_CLOSE, 0, 0); return; }
    if (at < acts.size() && !acts[at].empty()) { Press(atoi(acts[at++].c_str())); PostMessageW(g_window, WM_NULL, 0, 0); return; }
    over = true, save(s + L".png"), PostMessageW(g_window, WM_CLOSE, 0, 0);
};
