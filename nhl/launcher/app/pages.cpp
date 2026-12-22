#include "pages.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>

#include "../ini.h"
#include "../pkg.h"
#include "../trax.h"
#include "imgui_internal.h"
#include "look.h"
#include "plat.h"
#include "sony.h"
#include "version.h"

using namespace look;
namespace fs = std::filesystem;

namespace {
constexpr const char* kFolder = "NHL Legacy";
constexpr uint64_t kGB = 1ull << 30;   // as Explorer counts

std::string gb(uint64_t n) { return std::to_string(n / kGB) + " GB"; }
fs::path loaded_update() { std::error_code ec; return fs::temp_directory_path(ec) / "NHL Legacy update 1.01.pkg"; }
std::string percent(double f) { return std::to_string((int)(std::clamp(f, 0.0, 1.0) * 100)) + "%"; }

// The installer's messages name its files and formats; a player needs to know what to do.
bool has(const std::string& e, const char* part) { return e.find(part) != std::string::npos; }

std::string game_error(const std::string& e)
{
    if (e.empty()) return e;
    if (has(e, "still encrypted")) return "This ISO is encrypted. Decrypt it first.";
    if (has(e, "This folder has no")) return "This is not a PS3 game. Choose the folder that contains PS3_GAME.";
    if (const size_t p = e.find(" (BL"); e.rfind("This is ", 0) == 0 && p != std::string::npos)
        return e.substr(0, p) + ". You need NHL Legacy Edition.";
    if (has(e, "cannot open")) return "This file cannot be opened.";
    if (has(e, "unreadable") || has(e, "read error") || has(e, "corrupt")) return "This copy is damaged or encrypted.";
    return "This is not a PS3 game.";
}

std::string update_error(const std::string& e)
{
    if (e.empty()) return e;
    if (has(e, "This is update version")) return "This is another version. You need 1.01.";
    if (has(e, "This is not an NHL Legacy")) return "This update is for another game.";
    if (has(e, "cannot open")) return "This file cannot be opened.";
    if (has(e, "damaged") || has(e, "read error")) return "This file is damaged.";
    return "This is not a PS3 update. Choose the .pkg file.";
}

std::string install_error(const std::string& e)
{
    std::string s = "Your copy of the game is damaged.";
    if (has(e, "write") || has(e, "copy") || has(e, "finish") || has(e, "place")) s = "A file could not be written. Is the drive full?";
    else if (has(e, "update") || has(e, "EBOOT")) s = "The update is damaged. Go back and choose it again.";
    return s + " Details are in logs\\install.log.";
}

// A page's width: what the window has, up to where a row's text and its buttons still
// read as one line.
float page_width(ImVec2 size, float most = 960) { return std::min(most * S, size.x - 80 * S); }

// Can this user write there? Asked at the nearest folder that exists.
bool can_write(fs::path p)
{
    std::error_code ec;
    while (!p.empty() && !fs::is_directory(p, ec) && p != p.parent_path()) p = p.parent_path();
    const fs::path probe = p / ".nhl_legacy_write_test";
    { std::ofstream f(probe); if (!f) return false; }
    fs::remove(probe, ec);
    return true;
}

const char* step_label(int step, int steps)
{
    switch (step + (steps == 4 ? 1 : 0)) {   // a folder needs no reading
    case 1: return "Reading your ISO";
    case 2: return "Preparing the game";
    case 3: return "Preparing the videos";
    case 4: return "Installing the update";
    default: return "Finishing";
    }
}
}  // namespace

struct RowButton { const char* id; std::string label; Kind kind; std::function<void()> act; };

App::~App()
{
    progress.cancel = true;
    load_cancel = true;
    if (worker.joinable()) worker.join();
    if (loader.joinable()) loader.join();
}

void App::start(const std::vector<std::string>& args, const path& exe)
{
    path program;
    bool removing = false;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "--remove" && i + 1 < args.size()) { dir = plat::from_utf8(args[++i]); removing = true; }
        else if (args[i] == "--program" && i + 1 < args.size()) program = plat::from_utf8(args[++i]);
    }
    source = package::find(exe, program);
    given = server_of(exe);
    const path here = exe.parent_path();
    std::error_code ec;
    if (removing) go(Page::Remove, "remove");
    else if (!source.zip_size && install_complete(here.wstring())) { dir = here; enter_home(); }
    else {
        const path old = plat::registered_dir();
        if (!source.zip_size && fs::exists(here / "program_files.txt", ec)) dir = here;   // the game files are gone
        else dir = old.empty() ? plat::programs_dir() / kFolder : old;
        check_dir();
        go(Page::Setup, dir_used ? "install" : "iso");
    }
    Ini ini;
    if (ini.load((dir / "nhl_settings.ini").wstring())) {
        const std::string t = ini.get("launcher", "theme");
        if (!t.empty()) set_theme(t == "light");
    }
}

void App::save_theme()
{
    if (page == Page::Home || page == Page::SignIn) save("launcher", "theme", look::light ? "light" : "dark");   // setup writes it with the rest
}

void App::go(Page p, const char* first)
{
    page = p;
    focus = first;
}

// The controller and the keys need a place to start on every page; the mouse does not.
void App::focus_on(const char* id)
{
    if (focus != id || (!pad_used && !jumping && !ImGui::GetIO().NavVisible)) return;     // with the mouse it waits for the controller's first press
    focus.clear();
    jumping = false;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    // The item that is left, drawn later in this frame in another window, would take it back.
    if (g.NavWindow != ImGui::GetCurrentWindow()) g.NavId = 0;
    ImGui::SetKeyboardFocusHere(-1);
    ImGui::SetNavCursorVisible(true);
}

// ---- what the player brings ----------------------------------------------------

void App::picked(Pick what, const path& p)
{
    if (busy()) return;
    std::string info;
    switch (what) {
    case Pick::Iso:
    case Pick::GameFolder:
        game = {};
        game.error = game_error(check_game_source(p.wstring(), &info));
        if (game.error.empty()) {
            game.src = p;
            game.found = info.find("Europe") != std::string::npos ? "European disc" : "US disc";
        }
        check_dir();
        break;
    case Pick::Update:
        update = {};
        update.error = update_error(check_update_source(p.wstring(), &info));
        if (update.error.empty()) { update.src = p; update.found = "Version 1.01"; }
        break;
    case Pick::Target: set_dir(p); break;
    default: break;
    }
}

void App::drop(const path& p)
{
    if (page != Page::Setup || busy()) return;
    std::error_code ec;
    std::string ext = plat::utf8(p.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (ext == ".pkg") { if (!loader.joinable()) picked(Pick::Update, p); }
    else picked(fs::is_directory(p, ec) ? Pick::GameFolder : Pick::Iso, p);
}

void App::picked(Pick what, const std::vector<path>& all)
{
    if (all.empty()) return;
    if (what == Pick::Songs) add_songs({ { add_to, all } });
    else if (what == Pick::Pack) pick_pack(all[0]);
    else if (what == Pick::Mod || what == Pick::ModFolder) add_mods(all);
    else picked(what, all[0]);
}

void App::load_update()
{
    if (loader.joinable()) return;
    update = {};
    load_cancel = load_done = false;
    load_frac = 0;
    load_error.clear();
    loader = std::thread([this] {
        std::error_code ec;
        const path file = loaded_update();
        PkgFile old;
        auto good = [&](PkgFile& k) { return k.open(file.wstring()) && k.verify_digest([this](double) { return !load_cancel; }); };
        if (!fs::exists(file, ec) || !good(old)) {
            old.close();
            load_error = plat::download(kUpdateUrl, file, load_frac, load_cancel);
            PkgFile now;
            if (load_error.empty() && !good(now)) load_error = load_cancel ? "cancelled" : "The download is damaged. Try again.";
        }
        if (load_error.empty()) update.src = file;
        else fs::remove(file, ec);
        load_done = true;
    });
}

void App::set_dir(const path& p)
{
    std::error_code ec;
    // A folder with other things in it gets one of our own inside.
    const bool ours = install_complete(p.wstring()) || fs::exists(p / "program_files.txt", ec);
    dir = ours || p.filename() == kFolder ? p : p / kFolder;
    check_dir();
}

void App::check_dir()
{
    std::error_code ec;
    dir_error.clear();
    if (repairing) { dir_used = false; return; }    // the folder is this one, and has room
    dir_used = install_complete(dir.wstring());
    if (!can_write(dir)) { dir_error = "Only an administrator can write here. Choose another folder."; dir_used = false; return; }
    if (dir_used) { dir_note = "Already installed here. Saves and settings stay."; return; }
    // A folder stays where it is and is only read.
    const uint64_t all = (game.src.empty() || fs::is_regular_file(game.src, ec) ? 10 : 3) * kGB;
    const uint64_t have = package::folder_size(dir / "game") + package::folder_size(dir / "data");
    const uint64_t need = all > have ? all - have : 0;
    path p = dir;
    while (!fs::exists(p, ec) && p != p.parent_path()) p = p.parent_path();
    const uint64_t room = fs::space(p, ec).available;
    if (ec) { dir_error = "This drive cannot be read. Choose another folder."; return; }
    if (room < need) dir_error = "Needs " + gb(need) + ", only " + gb(room) + " free";
    dir_note = "Needs " + gb(need) + ", " + gb(room) + " free";
}

// ---- the controller's file list --------------------------------------------------

void App::choose(Pick what)
{
    const char* own = what == Pick::Songs ? SDL_GetUserFolder(SDL_FOLDER_MUSIC) : what == Pick::Pack || what == Pick::Mod || what == Pick::ModFolder ? SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS) : nullptr;
    path from = what == Pick::Target ? dir.parent_path() : own ? plat::from_utf8(own) : path();
    if (!from.has_filename()) from = from.parent_path();       // "...\\Music\\", as SDL gives it
    ticked.clear();
    if (!pad_used) { system_dialog(window, what, from); return; }
    pick = what;
    page = Page::Browse;
    std::error_code ec;
    open_list(fs::is_directory(from, ec) ? from : path());
}

void App::open_list(path p, path from)
{
    at = p;
    entries.clear();
    list_error.clear();
    if (p.empty()) {
        for (const path& d : plat::drives()) entries.push_back({ d, plat::utf8(d), true });
    } else {
        auto wanted = [&](const path& f, const std::string& ext) {
            if (pick == Pick::Songs) return is_song_file(f.wstring(), add_to == trax_dir());
            return pick == Pick::Iso ? ext == ".iso" : pick == Pick::Update ? ext == ".pkg" : pick == Pick::Mod ? ext == ".zip" : pick == Pick::Pack && (ext == ".nhlaudio" || ext == ".zip");
        };
        std::error_code ec;
        fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
        if (ec) list_error = "This folder cannot be opened.";
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            const std::string name = plat::utf8(it->path().filename());
            const bool folder = it->is_directory(e2);
            std::string ext = plat::utf8(it->path().extension());
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (name[0] == '.' || name[0] == '$' || (!folder && !wanted(it->path(), ext))) continue;
            entries.push_back({ it->path(), name, folder });
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.folder != b.folder) return a.folder;
            return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(), b.name.end(),
                                                [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
        });
    }
    focus = "back";
    if (!entries.empty()) focus = "e0";
    for (size_t i = 0; i < entries.size(); i++) if (entries[i].p == from) focus = "e" + std::to_string(i);
}

void App::close_list()
{
    if (pick == Pick::Mod || pick == Pick::ModFolder) { go(Page::Home, pick == Pick::Mod ? "addzip" : "addfolder"); return; }
    if (pick == Pick::Songs || pick == Pick::Pack) { go(Page::Home, pick == Pick::Songs ? "add" : "import"); return; }
    go(Page::Setup, pick == Pick::Iso ? "iso" : pick == Pick::GameFolder ? "folder" : pick == Pick::Update ? "pkg" : "dir");
}

// ---- the work ------------------------------------------------------------------

void App::install()
{
    if (busy()) return;
    go(Page::Installing, "cancel");
    progress.cancel = progress.failed = progress.done = work_done = false;
    progress.step = 0;
    progress.steps = 1;
    progress.frac = 0;
    { std::lock_guard<std::mutex> l(progress.m); progress.log.clear(); }
    program_frac = 0;
    work_error.clear();
    const std::string theme = look::light ? "light" : "dark";
    job = Job::Install;
    worker = std::thread([this, theme, whole = !dir_used, anew = repairing] {
        work_error = package::install(source, dir, program_frac, progress.cancel);
        if (work_error.empty() && whole) {
            run_install({ dir.wstring(), game.src.wstring(), update.src.wstring(), L"", anew }, progress);
            std::string log;
            { std::lock_guard<std::mutex> l(progress.m); log = progress.log; }
            std::error_code ec;
            fs::create_directories(dir / "logs", ec);
            std::ofstream(dir / "logs" / "install.log", std::ios::binary) << log;
            if (progress.failed) {
                const size_t p = log.rfind("ERROR: ");
                work_error = p == std::string::npos ? "cancelled" : install_error(log.substr(p + 7, log.find('\n', p) - p - 7));
            }
        }
        if (work_error.empty() && !anew) {
            Ini ini;
            ini.load((dir / "nhl_settings.ini").wstring());
            ini.set("launcher", "theme", theme);
            if (!given.empty()) ini.set("online", "server", given);
            ini.save((dir / "nhl_settings.ini").wstring(), kIniHead);
            const std::string v = package::installed(dir).version;
            work_error = plat::register_app(dir, v.empty() ? APP_VERSION : v, package::folder_size(dir), menu, desktop);
        }
        std::error_code ec;
        if (work_error.empty()) fs::remove(loaded_update(), ec);   // it is in the installation now
        work_done = true;
    });
}

void App::remove()
{
    if (busy()) return;
    work_done = false;
    work_error.clear();
    job = Job::Remove;
    worker = std::thread([this] {
        work_error = package::uninstall(dir, keep);
        std::error_code ec;
        if (!fs::exists(dir / package::kLauncher, ec)) plat::unregister_app(dir);
        work_done = true;
    });
}

// A thread that has finished hands its result to the page.
void App::poll()
{
    poll_home();
    if (load_done && loader.joinable()) {
        loader.join();
        load_done = false;
        if (load_error.empty()) picked(Pick::Update, path(update.src));
        else if (load_error != "cancelled") update.error = load_error;
        if (page == Page::Setup) focus = "pkg";
    }
    if (!work_done || !worker.joinable()) return;
    worker.join();
    work_done = false;
    if (job == Job::Remove) { if (work_error.empty()) go(Page::Removed, "close"); return; }
    if (job == Job::Prepare) { prepared(); return; }
    if (job == Job::Update) { update_over(); return; }
    if (job == Job::Songs || job == Job::Import || job == Job::Export) { music_done(); return; }
    if (job == Job::Mods) { mods_done(); return; }
    if (job == Job::Report) { report_made(); return; }
    if (work_error.empty() && std::exchange(repairing, false)) go(Page::Home, "repair");
    else if (work_error.empty()) enter_home();
    else if (work_error == "cancelled") { work_error.clear(); check_dir(); go(Page::Setup, "install"); }
    else focus = "again";
}

// ---- drawing -------------------------------------------------------------------

float App::row(ImVec2 at, float width, const char* title, const std::vector<std::pair<std::string, ImU32>>& lines, bool ticked,
               const std::vector<RowButton>& buttons, bool first)
{
    const float bh = 34 * S;
    float bw = 0;
    for (const RowButton& b : buttons) bw += button_width(b.label) + 10 * S;
    const float tw = width - bw - 6 * S;
    float h = 22 * S;
    std::vector<float> lh;
    for (const auto& [s, c] : lines) { lh.push_back(std::max(18 * S, measure(s, 13, Font::Regular, tw).y)); h += lh.back(); }
    if (!first) ImGui::GetWindowDrawList()->AddLine(at, at + ImVec2(width, 0), C.line, S);
    const float pad = 17 * S, inner = std::max(h, bh);
    ImVec2 p = at + ImVec2(0, pad + (inner - h) / 2);
    text(p, title, 15, C.text, Font::Bold);
    p.y += 22 * S;
    for (size_t i = 0; i < lines.size(); i++) {
        float x = 0;
        if (ticked && !i) { tick(p + ImVec2(0, 4 * S), 10 * S, lines[i].second); x = 14 * S; }
        text(p + ImVec2(x, 0), lines[i].first, 13, lines[i].second, Font::Regular, tw - x);
        p.y += lh[i];
    }
    float x = at.x + width - bw + 10 * S;
    for (const RowButton& b : buttons) {
        const float w = button_width(b.label);
        if (button(b.id, ImVec2(x, at.y + pad + (inner - bh) / 2), ImVec2(w, bh), b.label, b.kind)) b.act();
        focus_on(b.id);
        x += w + 10 * S;
    }
    return inner + 2 * pad;
}

void App::draw_setup(ImVec2 o, ImVec2 size)
{
    const bool loading = loader.joinable();
    const float w = page_width(size), pad = 28 * S, in = w - 2 * pad;
    static float height = 0;                        // of the last frame; the text decides it
    const float x = o.x + std::round((size.x - w) / 2);
    float y = o.y + std::max(16 * S, std::round((size.y - height) / 2));
    const float top = y;
    const std::string head = repairing ? "Repair" : "Set up your game";
    const ImVec2 hs = measure(head, 26, Font::Bold);
    text(ImVec2(o.x + (size.x - hs.x) / 2, y), head, 26, C.text, Font::Bold);
    y += hs.y + 16 * S;

    static float card = 0;
    panel(ImVec2(x, y), ImVec2(x + w, y + card));
    const float card_top = y;
    y += 12 * S;
    const ImVec2 left(x + pad, 0);
    auto at_y = [&] { return ImVec2(left.x, y); };

    if (!dir_used) {
        std::vector<std::pair<std::string, ImU32>> l;
        std::vector<RowButton> b;
        if (!game.src.empty()) {
            l = { { game.found, C.good } };
            b = { { "iso", "Change", Kind::Quiet, [this] { game = {}; check_dir(); focus = "iso"; } } };
        } else {
            l = { game.error.empty() ? std::pair{ std::string("Decrypted ISO or folder"), C.dim } : std::pair{ game.error, C.error } };
            b = { { "iso", "Choose ISO", Kind::Quiet, [this] { choose(Pick::Iso); } }, { "folder", "Choose folder", Kind::Quiet, [this] { choose(Pick::GameFolder); } } };
        }
        y += row(at_y(), in, "NHL Legacy Edition", l, !game.src.empty(), b, true);

        if (loading) {
            l = { { "Downloading, " + percent(load_frac), C.dim } };
            b = { { "pkg", "Cancel", Kind::Quiet, [this] { load_cancel = true; } } };
        } else if (!update.src.empty()) {
            l = { { update.found, C.good } };
            b = { { "pkg", "Change", Kind::Quiet, [this] { update = {}; focus = "load"; } } };
        } else {
            l = { update.error.empty() ? std::pair{ std::string("95 MB from Sony"), C.dim } : std::pair{ update.error, C.error } };
            b = { { "load", load_error.empty() || load_error == "cancelled" ? "Download" : "Try again", Kind::Primary, [this] { load_update(); focus = "pkg"; } },
                  { "pkg", "Choose file", Kind::Quiet, [this] { choose(Pick::Update); } } };
        }
        y += row(at_y(), in, "Update 1.01", l, !loading && !update.src.empty(), b);
    }
    const ImU32 dc = dir_error.empty() ? C.dim : C.error;
    if (!repairing) {
    y += row(at_y(), in, "Install to", { { shorten(plat::utf8(dir), 13, in - button_width("Change") - 20 * S), dc }, { dir_error.empty() ? dir_note : dir_error, dc } },
             false, { { "dir", "Change", Kind::Quiet, [this] { choose(Pick::Target); } } }, dir_used);

    ImGui::GetWindowDrawList()->AddLine(at_y(), at_y() + ImVec2(in, 0), C.line, S);
    y += 17 * S;
    text(at_y() + ImVec2(0, 1 * S), "Shortcuts", 15, C.text, Font::Bold);
    float cx = x + w - pad - check_width("Desktop");
    const float cx1 = cx - 24 * S - check_width("Start menu");
    check("menu", ImVec2(cx1, y), "Start menu", &menu);
    check("desktop", ImVec2(cx, y), "Desktop", &desktop);
    y += 24 * S + 22 * S;
    }

    if (!source.ok()) y += text(at_y(), "This download is not complete. Download it again.", 13, C.error).y + 10 * S;
    const bool ready = source.ok() && dir_error.empty() && !loading && (dir_used || (!game.src.empty() && !update.src.empty()));
    if (button("install", at_y(), ImVec2(in, 40 * S), repairing ? "Repair" : dir_used ? "Use this installation" : "Install", Kind::Primary, ready, 15)) install();
    focus_on("install");
    y += 40 * S;
    if (repairing) {
        y += 10 * S;
        const bool back = button("leave", at_y(), ImVec2(in, 40 * S), "Cancel", Kind::Quiet, true, 15);
        focus_on("leave");
        if (back || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            if (loader.joinable()) load_cancel = true;
            repairing = false;
            go(Page::Home, "repair");
        }
        y += 40 * S;
    }
    y += pad;
    card = y - card_top;
    height = y - top;
}

void App::draw_list(ImVec2 o, ImVec2 size)
{
    const float w = page_width(size), x = o.x + std::round((size.x - w) / 2);
    float y = o.y + 24 * S;
    const bool folders = pick == Pick::GameFolder || pick == Pick::Target || pick == Pick::ModFolder, many = pick == Pick::Songs;
    const char* title = pick == Pick::Iso ? "Choose your ISO" : pick == Pick::GameFolder ? "Choose your game folder"
                      : pick == Pick::Update ? "Choose the update" : many ? "Add songs" : pick == Pick::Pack ? "Import" : pick == Pick::Mod || pick == Pick::ModFolder ? "Add mod" : "Install to";
    const std::string add = "Add " + std::to_string(ticked.size()) + (ticked.size() == 1 ? " song" : " songs");
    text(ImVec2(x, y), title, 20, C.text, Font::Bold);
    const float bw = button_width("Cancel"), uw = button_width(many ? add : "Use this folder");
    bool leave = button("back", ImVec2(x + w - bw, y - 2 * S), ImVec2(bw, 34 * S), "Cancel", Kind::Quiet);
    focus_on("back");
    path use;
    if (folders && !at.empty()) {
        if (button("use", ImVec2(x + w - bw - uw - 10 * S, y - 2 * S), ImVec2(uw, 34 * S), "Use this folder", Kind::Primary)) use = at;
        focus_on("use");
    }
    if (many && !ticked.empty()) {
        // X when it is let go: until then the library keeps the selection to itself.
        const bool done = button("use", ImVec2(x + w - bw - uw - 10 * S, y - 2 * S), ImVec2(uw, 34 * S), add, Kind::Primary) || ImGui::IsKeyReleased(ImGuiKey_GamepadFaceLeft);
        focus_on("use");
        // From anywhere in the list, however long it is.
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        if (g.NavMoveSubmitted && g.NavMoveDir == ImGuiDir_Right && g.NavWindow != ImGui::GetCurrentWindow()) jump("use");
        if (done) { const std::vector<path> all = ticked; close_list(); picked(Pick::Songs, all); return; }
    }
    y += 30 * S;
    text(ImVec2(x, y), shorten(at.empty() ? "This PC" : plat::utf8(at), 13, w - bw - uw - 30 * S), 13, C.dim);
    y += 30 * S;

    path into;
    ImGui::SetCursorScreenPos(ImVec2(x - 6 * S, y));
    ImGui::BeginChild("list", ImVec2(w + 12 * S, o.y + size.y - y - 8 * S), ImGuiChildFlags_NavFlattened);
    const float rh = 38 * S;
    const ImVec2 base = ImGui::GetCursorScreenPos();
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        const std::string id = "e" + std::to_string(i);
        const ImVec2 a = base + ImVec2(6 * S, 4 * S + rh * i);
        ImGui::SetCursorScreenPos(a);
        const bool hit = ImGui::InvisibleButton(id.c_str(), ImVec2(w - 8 * S, rh), ImGuiButtonFlags_EnableNav);
        if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(a, a + ImVec2(w - 8 * S, rh), C.hover, 4 * S);
        focus_on(id.c_str());
        icon(at.empty() ? Icon::Drive : e.folder ? Icon::Folder : Icon::File, a + ImVec2(20 * S, rh / 2), e.folder ? C.dim : C.accent);
        text(a + ImVec2(42 * S, (rh - measure(e.name, 14).y) / 2), shorten(e.name, 14, w - 60 * S), 14, C.text);
        const auto mark = std::find(ticked.begin(), ticked.end(), e.p);
        if (mark != ticked.end()) tick(a + ImVec2(w - 34 * S, (rh - 14 * S) / 2), 14 * S, C.accent);
        if (!hit) continue;
        if (e.folder) into = e.p;
        else if (!many) use = e.p;
        else if (mark != ticked.end()) ticked.erase(mark);
        else ticked.push_back(e.p);
    }
    if (entries.empty())
        text(base + ImVec2(6 * S, 8 * S), !list_error.empty() ? list_error : pick == Pick::Iso ? "No ISO here" : pick == Pick::Update ? "No update file here" : many ? "No songs here" : pick == Pick::Mod ? "No zip here" : pick == Pick::Pack ? "No music file here" : "No folders here", 14, C.dim);
    ImGui::Dummy(ImVec2(1, 4 * S));
    ImGui::EndChild();

    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (at.empty()) leave = true;
        else { const path up = at.parent_path(); open_list(up == at ? path() : up, at); return; }
    }
    if (!into.empty()) open_list(into);
    else if (!use.empty()) { close_list(); picked(pick, std::vector<path>{ use }); if (!game.src.empty() && pick == Pick::GameFolder) focus = "iso"; }
    else if (leave) close_list();
}

void App::draw_installing(ImVec2 o, ImVec2 size)
{
    const bool failed = !work_error.empty() && !worker.joinable();
    const float w = page_width(size, 640), pad = 28 * S, in = w - 2 * pad;
    const float body = failed ? measure(work_error, 14, Font::Regular, in).y + 20 * S : 50 * S;
    const float h = pad * 2 + 38 * S + body + 40 * S;
    const ImVec2 a(o.x + std::round((size.x - w) / 2), o.y + std::round((size.y - h) / 2));
    panel(a, a + ImVec2(w, h));
    ImVec2 p = a + ImVec2(pad, pad);
    text(p, failed ? "Installation stopped" : repairing ? "Repairing" : "Installing", 20, C.text, Font::Bold);
    p.y += 38 * S;
    if (failed) {
        text(p, work_error, 14, C.error, Font::Regular, in);
        p.y += body;
        const float bw = (in - 10 * S) / 2;
        if (button("again", p, ImVec2(bw, 40 * S), "Try again", Kind::Primary)) install();
        focus_on("again");
        if (button("back", p + ImVec2(bw + 10 * S, 0), ImVec2(bw, 40 * S), "Back", Kind::Quiet)) { work_error.clear(); check_dir(); go(Page::Setup, "install"); }
        return;
    }
    // The parts' share of the time, roughly; without an ISO the first is skipped.
    static constexpr double kShare[] = { 0, .55, .25, .08, .10, .02 };
    const int step = progress.step, steps = progress.steps, k = step + (steps == 4 ? 1 : 0);
    double f = .05 * program_frac;
    if (step) {
        double before = 0, all = 0;
        for (int i = steps == 4 ? 2 : 1; i <= 5; i++) { all += kShare[i]; if (i < k) before += kShare[i]; }
        f = .05 + .95 * (before + kShare[std::clamp(k, 1, 5)] * std::clamp((double)progress.frac, 0.0, 1.0)) / all;
    }
    static double shown = 0;                      // never backwards within one run
    shown = step || program_frac > .5 ? std::max(shown, f) : f;
    look::progress(p, in, shown);
    const std::string pc = percent(shown);
    text(p + ImVec2(0, 16 * S), progress.cancel ? "Stopping" : step ? step_label(step, steps) : "Copying the program", 13, C.dim);
    text(p + ImVec2(in - measure(pc, 13).x, 16 * S), pc, 13, C.dim);
    p.y += body;
    if (button("cancel", p, ImVec2(in, 40 * S), "Cancel", Kind::Quiet, !progress.cancel)) progress.cancel = true;
    focus_on("cancel");
}

void App::draw_remove(ImVec2 o, ImVec2 size)
{
    const bool gone = page == Page::Removed;
    const float w = page_width(size, 640), pad = 28 * S, in = w - 2 * pad;
    const std::string where = plat::utf8(dir);
    const std::string note = !gone ? where : keep ? "Your saves, music, mods and settings are still in " + where + "." : "";
    const float nh = note.empty() ? 12 * S : measure(note, 13, Font::Regular, in).y + 18 * S;
    const float eh = work_error.empty() ? 0 : measure(work_error, 13, Font::Regular, in).y + 14 * S;
    const float h = pad * 2 + 36 * S + nh + (gone ? 0 : 44 * S) + eh + 40 * S;
    const ImVec2 a(o.x + std::round((size.x - w) / 2), o.y + std::round((size.y - h) / 2));
    panel(a, a + ImVec2(w, h));
    ImVec2 p = a + ImVec2(pad, pad);
    text(p, gone ? "NHL Legacy is uninstalled" : "Uninstall NHL Legacy?", 20, C.text, Font::Bold);
    p.y += 36 * S;
    if (nh) { text(p, note, 13, C.dim, Font::Regular, in); p.y += nh; }
    if (gone) {
        if (button("close", p, ImVec2(in, 40 * S), "Close", Kind::Primary)) quit = true;
        focus_on("close");
        return;
    }
    check("keep", p, "Keep saves, music, mods and settings", &keep);
    p.y += 44 * S;
    if (eh) { text(p, work_error, 13, C.error, Font::Regular, in); p.y += eh; }
    const float bw = (in - 10 * S) / 2;
    if (button("remove", p, ImVec2(bw, 40 * S), busy() ? "Uninstalling" : "Uninstall", Kind::Primary, !busy())) remove();
    focus_on("remove");
    if (button("no", p + ImVec2(bw + 10 * S, 0), ImVec2(bw, 40 * S), "Cancel", Kind::Quiet, !busy())) quit = true;
}

void App::draw(ImVec2 o, ImVec2 size)
{
    // As on the website: always in sight, the version on the left. The buttons are shown to
    // whoever used a controller last.
    const bool ours = page == Page::Home || page == Page::SignIn || page == Page::News;
    const float bar = 29 * S;
    const ImVec2 in(size.x, size.y - bar);
    const Page now = page;
    area = Area::None;
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if (ImGuiWindow* w = ImGui::GetCurrentWindow(); now == Page::Home && g.NavId && g.NavWindow && g.NavWindow->RootWindowForNav == w) {
        const ImVec2 c = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
        area = c.y < o.y ? Area::Bar : c.x < o.x + 190 * S ? Area::Menu : Area::Page;
    }
    switch (now) {
    case Page::Setup: draw_setup(o, in); break;
    case Page::Browse: draw_list(o, in); break;
    case Page::Installing: draw_installing(o, in); break;
    case Page::Home: draw_home(o, in); break;
    case Page::SignIn: draw_sign(o, in); break;
    case Page::News: draw_news(o, in); break;
    case Page::Remove:
    case Page::Removed: draw_remove(o, in); break;
    }
    const ImVec2 f(o.x, o.y + size.y - bar);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(f, o + size, C.side);
    dl->AddRectFilled(f, ImVec2(o.x + size.x, f.y + std::max(1.0f, std::floor(S))), C.line);
    if (ours && !version.empty()) {
        const std::string t = "Version " + version;
        text(f + ImVec2(16 * S, (bar - measure(t, 12).y) / 2), t, 12, C.dim);
    }
    if (!pad_used) return;
    ImVec2 r(o.x + size.x - 16 * S, f.y + bar / 2);
    if (now == Page::Home && tab == Tab::Mods && !grabbed.empty()) {
        r.x -= hint(r, "B", "Cancel") + 18 * S;
        r.x -= hint(r, "A", "Done") + 18 * S;
        hint(r, "\xE2\x86\x91 \xE2\x86\x93", "Move");
        return;
    }
    const bool list = !g.OpenPopupStack.empty();
    if (list || (now == Page::Setup && repairing) || now == Page::Browse || now == Page::SignIn || now == Page::News) r.x -= hint(r, "B", "Back") + 18 * S;
    else if (now == Page::Home && (area == Area::Page || area == Area::Bar)) r.x -= hint(r, "B", area == Area::Page && (view != View::Main || keys) ? "Back" : "Menu") + 18 * S;
    if (keys && (now == Page::SignIn || (now == Page::Home && (tab == Tab::Music || tab == Tab::Help)))) r.x -= hint(r, "X", "Delete") + 18 * S;
    if (now == Page::Browse && pick == Pick::Songs && !ticked.empty()) r.x -= hint(r, "X", "Add") + 18 * S;
    if (now == Page::Home && area == Area::Page && (view == View::Servers || (tab == Tab::Mods && view == View::Main)) && removable) r.x -= hint(r, "X", "Remove") + 18 * S;
    r.x -= hint(r, "A", "Select") + 18 * S;
    if (now == Page::Home && !list) hint(r, "LB  RB", "Pages");
}
