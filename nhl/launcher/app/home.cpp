// The start page, the sign-in and everything between the Play button and the game: the
// account (lcconnect status, link, claim, signout), the launcher's own update (lcconnect
// launcher), the season the server plays (lcconnect season) and the connection the game runs over (lcconnect itself).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>

#include "../audio_pack.h"
#include "../bug_report.h"
#include "../ini.h"
#include "../trax.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"
#include "plat.h"

using namespace look;
namespace fs = std::filesystem;

namespace {
constexpr const char* kServer = "Legacy Connected";
constexpr const char* kIniHead = "; NHL Legacy native settings. Written by the launcher; hand edits are kept.";
constexpr const char* kBind = "127.0.0.1";
constexpr double kLoadShare = .9;       // the download's part of an update

// The value of "key" in the flat JSON object of an lcconnect line: a string, or a number or
// true as text; "" when it is missing.
std::string field_of(const std::string& j, const char* key)
{
    const std::string k = std::string("\"") + key + "\":";
    size_t p = j.find(k);
    if (p == std::string::npos) return "";
    p += k.size();
    std::string out;
    if (j[p] != '"') {
        for (; p < j.size() && j[p] != ',' && j[p] != '}'; p++) out += j[p];
        return out;
    }
    for (p++; p < j.size() && j[p] != '"'; p++) {
        if (j[p] == '\\' && p + 1 < j.size()) p++;
        out += j[p];
    }
    return out;
}

// What the player reads for a code of lcconnect or the server.
std::string words(const std::string& code)
{
    if (code == "wrong_code") return "This code is wrong or has expired.";
    if (code == "too_many") return "Too many attempts. Wait a minute.";
    if (code == "timeout") return "Sign-in timed out.";
    if (code == "signed_out") return "This launcher was signed out.";
    if (code == "waiting") return "An admin has to approve your account first.";
    if (code == "blocked") return "Your account is blocked.";
    if (code == "unreachable") return std::string(kServer) + " is not reachable.";
    if (code == "bad_address") return "This is not a server address.";
    if (code == "no_server") return "There is no Legacy Connected server here.";
    if (code == "only_code") return "This server needs a code.";
    return "That did not work. Try again.";
}
bool about_account(const std::string& code) { return code == "signed_out" || code == "waiting" || code == "blocked"; }

std::string season_name(int year)
{
    char b[16];
    snprintf(b, sizeof b, "%d-%02d", year, (year + 1) % 100);
    return b;
}

std::string stamp()
{
    SDL_Time t = 0;
    SDL_DateTime d = {};
    SDL_GetCurrentTime(&t);
    SDL_TimeToDateTime(t, &d, true);
    char b[40];
    snprintf(b, sizeof b, "game_%04d%02d%02d_%02d%02d%02d", d.year, d.month, d.day, d.hour, d.minute, d.second);
    return b;
}

// "AB-CD-EF-GH-JK", as the website shows it.
std::string pairs(const std::string& v)
{
    std::string out;
    int n = 0;
    for (char c : v) {
        if (c == '-' || n == 10) continue;
        if (n && n % 2 == 0) out += '-';
        out += c;
        n++;
    }
    return out;
}
size_t letters(const std::string& v) { return v.size() - std::count(v.begin(), v.end(), '-'); }
}  // namespace

// "NHL Legacy (lc.example.org).exe": the website puts its own address into the download's
// name, so nobody types it. '_' stands for the ':' of a port. A browser may add " (1)".
std::string server_of(const fs::path& exe)
{
    const std::string n = plat::utf8(exe.stem());
    for (size_t a = n.find('('); a != std::string::npos; a = n.find('(', a + 1)) {
        const size_t b = n.find(')', a);
        if (b == std::string::npos) break;
        std::string s = n.substr(a + 1, b - a - 1);
        std::replace(s.begin(), s.end(), '_', ':');
        const bool safe = !s.empty() && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") == std::string::npos;
        if (safe && (s.find('.') != std::string::npos || s.rfind("localhost", 0) == 0)) return s;
    }
    return "";
}

void App::save(const char* section, const char* key, const std::string& value)
{
    const std::wstring f = (dir / "nhl_settings.ini").wstring();
    Ini ini;
    if (!ini.load(f)) return;
    ini.set(section, key, value);
    ini.save(f, kIniHead);
}

void App::enter_home()
{
    plat::first(dir / "Launcher.exe");      // right after setup we are the download, not the installed file
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    server = ini.get("online", "server");
    online = ini.get("launcher", "online", server.empty() ? "0" : "1") == "1";
    std::error_code ec;
    fs::create_directories(dir / "logs", ec);
    go(Page::Home, "play");
    if (!photo)
        for (const fs::path& f : { dir / "data" / "update" / "PIC1.PNG", dir / "game" / "PS3_GAME" / "PIC1.PNG" }) {
            SDL_Surface* s = fs::exists(f, ec) ? SDL_LoadPNG(plat::utf8(f).c_str()) : nullptr;
            if (!s) continue;
            photo = SDL_CreateTextureFromSurface(renderer, s);
            SDL_DestroySurface(s);
            if (photo) break;
        }
    // One that was loaded while the game was played offline.
    if (!updated && fs::exists(dir / "data" / "launcher" / "update.exe", ec)) { to_update = true; update_share = 0; }
    look_up();
}

// ---- the helper ------------------------------------------------------------------

bool App::helper(Child& c, const std::vector<std::string>& args, const char* log)
{
    return c.start({ .exe = dir / "lcconnect.exe", .args = args, .dir = dir, .err = dir / "logs" / log, .talk = true });
}

void App::ask(const std::string& cmd, const std::vector<std::string>& more)
{
    std::vector<std::string> a = { cmd, "-watch-stdin", "-server", server };
    a.insert(a.end(), more.begin(), more.end());
    asked = cmd;
    reply.clear();
    if (!helper(account, a, "account.log")) answered();
}

// Who is signed in, and does the server answer?
void App::look_up()
{
    problem.clear();
    if (server.empty()) { link = Link::Out; return; }
    link = Link::Checking;
    ask("status");
}

void App::answered()
{
    const std::string cmd = std::exchange(asked, ""), code = field_of(reply, "code");
    const bool in = field_of(reply, "linked") == "true";
    if (const std::string w = field_of(reply, "web"); !w.empty()) web = w;
    if (in) name = field_of(reply, "name");
    if (cmd == "signout") return;
    if (cmd == "status") {
        const bool naming = page == Page::SignIn && step == Step::Server;
        link = in ? (code == "unreachable" ? Link::Unreachable : Link::In) : Link::Out;
        if (!in) { name.clear(); sign_error = about_account(code) ? words(code) : ""; }
        if (naming) {
            if (in || code.empty() || about_account(code)) {
                save("online", "server", server);
                if (in) go(Page::Home, "play");
                else sign(Step::Choose, sign_error);
            } else {
                sign_error = words(code);
                server.clear();
                focus = "field";
            }
        } else if (to_sign) sign(Step::Choose, sign_error);
        to_sign = false;
        if (link == Link::In) catch_up();
        return;
    }
    // link and claim
    if (in) {
        link = Link::In;
        go(Page::Home, "play");
        catch_up();
    } else if (cmd == "claim") { sign_error = words(code); focus = "field"; }
    else sign(code == "only_code" ? Step::Code : Step::Choose, words(code));
}

// The line to type in is another thing for the keyboard than for the controller, so the
// selection has to be put on it again.
void App::pad_pressed()
{
    if (!pad_used && page == Page::SignIn && focus.empty()) focus = step == Step::Choose ? "browser" : step == Step::Browser ? "cancel" : "field";
    pad_used = true;
}

void App::sign(Step s, const std::string& error)
{
    page = Page::SignIn;
    step = s;
    sign_error = error;
    typed.clear();
    keys = false;
    focus = s == Step::Choose ? "browser" : s == Step::Browser ? "cancel" : "field";
}

void App::sign_out()
{
    season.stop();
    newer.stop();
    load = update_load = -1;
    link = Link::Out;
    name.clear();
    sign_error.clear();
    problem.clear();
    ask("signout");
}

// ---- the launcher's update --------------------------------------------------------

// Everything the server wants us to have: its build of the launcher and the game, and then
// its season. Offline the update is only loaded, and put in place at the next start.
void App::catch_up()
{
    if (newer.on() || season.on() || to_update || (busy() && job == Job::Update)) return;
    problem.clear();
    update_failed = false;
    newer_reply.clear();
    update_share = 0;
    if (!helper(newer, { "launcher", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "launcher"), "-id", package::installed(dir).id }, "update.log")) newer_done();
}

// The server knows us no longer, or does not answer. playing: the player waits for the game.
bool App::turned_away(const std::string& code, bool playing)
{
    if (code == "unreachable") { link = Link::Unreachable; return true; }
    if (!about_account(code)) return false;
    link = Link::Out;
    name.clear();
    if (playing) sign(Step::Choose, words(code));
    else sign_error = words(code);
    return true;
}

void App::newer_done()
{
    update_load = -1;
    const std::string code = field_of(newer_reply, "code");
    const bool good = field_of(newer_reply, "linked") == "true" && field_of(newer_reply, "error").empty();
    if (good && field_of(newer_reply, "update") != "true") {
        link = Link::In;
        updated = false;
        if (online) get_season();
        else want_play = false;
        return;
    }
    const bool playing = std::exchange(want_play, false);
    if (good && !updated) { to_update = online; return; }
    if (!good && turned_away(code, playing && online)) return;
    // Also when the update that was just put in place is again not the server's.
    updated = false;
    update_failed = online;
    if (online) problem = code == "full" ? "The drive is full." : "The update failed.";
}

void App::put_update()
{
    to_update = false;
    job = Job::Update;
    work_error.clear();
    program_frac = 0;
    worker = std::thread([this] {
        std::error_code ec;
        const fs::path file = dir / "data" / "launcher" / "update.exe";
        work_error = package::update(package::find(file), dir, program_frac, progress.cancel);
        std::ofstream(dir / "logs" / "updates.log", std::ios::app) << (work_error.empty() ? "in place: " + package::installed(dir).version : work_error) << "\n";
        fs::remove(file, ec);       // one that did not work is loaded anew
        if (work_error.empty()) plat::registered_version(dir, package::installed(dir).version);
        work_done = true;
    });
}

void App::update_over()
{
    if (work_error.empty() && plat::start(dir / package::kLauncher, { "--updated" }, dir)) { quit = true; return; }
    if (!online) return;
    update_failed = true;
    problem = "The update failed.";
}

// ---- the season ------------------------------------------------------------------

void App::get_season()
{
    if (season.on()) return;
    problem.clear();
    season_reply.clear();
    loaded = false;
    if (!helper(season, { "season", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "season") }, "season.log")) season_done();
}

void App::season_done()
{
    load = -1;
    const bool start = std::exchange(want_play, false) && !loaded;
    const std::string code = field_of(season_reply, "code");
    if (field_of(season_reply, "linked") == "true" && field_of(season_reply, "error").empty()) {
        link = Link::In;
        year = atoi(field_of(season_reply, "year").c_str());
        if (start && online) prepare();
        return;
    }
    if (!turned_away(code, start)) { problem = code == "full" ? "The drive is full." : "The download failed."; retry = true; }
}

// ---- playing ---------------------------------------------------------------------

void App::play()
{
    problem.clear();
    crashed = false;
    if (!online) { prepare(); return; }
    if (server.empty()) { sign(Step::Server); return; }
    if (link == Link::Unreachable) { look_up(); return; }
    if (link != Link::In) { sign(Step::Choose, sign_error); return; }
    want_play = true;       // the server may have something new since the last look
    catch_up();
}

// The game's update folder and roster are put together anew: online from the server's season
// alone, offline from the player's own mods.
void App::prepare()
{
    if (busy()) return;
    run = stamp();
    job = Job::Prepare;
    work_error.clear();
    const std::wstring s = online ? (dir / "data" / "season").wstring() : L"";
    worker = std::thread([this, s] {
        const std::wstring at = dir.wstring();
        std::ofstream log(dir / "logs" / (run + ".launcher.log"), std::ios::binary);
        std::string note;
        // The player's songs: without them the game still runs.
        if (std::string e = build_trax(at, &note); !e.empty()) log << "songs: " << e << "\n";
        if (std::string e = apply_pending_audio(at, nullptr); !e.empty()) log << "audio pack: " << e << "\n";
        note.clear();
        work_error = compose_hdd0(at, &note, s);
        log << (s.empty() ? "offline: " : "online: ") << note << "\n";
        note.clear();
        if (work_error.empty()) work_error = apply_roster(at, &note, s);
        log << "roster: " << note << "\n";
        if (!work_error.empty()) log << "ERROR: " << work_error << "\n";
        work_done = true;
    });
}

void App::prepared()
{
    if (!work_error.empty()) { problem = "The game files could not be prepared. Details are in the logs folder."; return; }
    if (!online) { start_game(); return; }
    std::vector<std::string> a = { "-watch-stdin", "-server", server, "-bind", kBind };
    if (year) { a.push_back("-profile"); a.push_back("t32-" + std::to_string(year)); }
    if (!helper(connection, a, (run + ".lcconnect.log").c_str())) problem = "lcconnect.exe is missing. Install the game again.";
    connecting = connection.on();
}

// The connection's first line: "ready <name>" or "error: ...".
void App::connected(const std::string& l)
{
    connecting = false;
    if (l.rfind("ready ", 0) == 0) { name = l.substr(6); start_game(); return; }
    connection.stop();
    auto has = [&](const char* s) { return l.find(s) != std::string::npos; };
    if (has("too old")) link = Link::Old;
    else if (has("not linked") || has("refused")) { to_sign = true; look_up(); }   // the answer says why
    else if (has("cannot listen") || has("UDP port")) problem = "The game is already running.";
    else link = Link::Unreachable;
}

void App::start_game()
{
    Child::Setup s = { .exe = dir / "NHLLegacy.exe", .dir = dir, .out = dir / "logs" / (run + ".out.log"), .err = dir / "logs" / (run + ".err.log") };
    // Online the server decides: these win over nhl_settings.ini.
    if (online)
        s.env = { { "PS3_NET_REDIRECT", kBind }, { "PSNR_SERVER", kBind }, { "PS3_NET_ONLINE", "1" }, { "PS3_NP_ONLINE_ID", name },
                  { "NHL_GM_CONNECTED", "1" }, { "NHL_OT_REALTIME", "1" }, { "NHL_JERSEY_CAP", "1" },
                  { "NHL_TEAM32", "0" /* the season's own file turns it on */ }, { "NHL_STOCK_NAMES", "0" }, { "NHL_MORE_LEAGUES", "0" }, { "NHL_MORE_TEAMS", "0" } };
    if (!game_run.start(s)) { problem = "NHLLegacy.exe is missing. Install the game again."; connection.stop(); return; }
    away = true;
}

void App::game_over(int code)
{
    connection.stop();
    away = false;
    crashed = code != 0;
    focus = "play";
    look_up();
}

void App::report()
{
    if (busy()) return;
    job = Job::Report;
    work_error.clear();
    worker = std::thread([this] {
        std::wstring zip;
        work_error = make_bug_report(dir.wstring(), "", &zip);
        report_file = zip;
        work_done = true;
    });
}

void App::poll_home()
{
    std::string l;
    int code = 0;
    while (account.line(l)) if (!l.empty()) reply = l;
    if (account.ended(code)) answered();
    while (season.line(l)) {
        if (l.empty()) continue;
        season_reply = l;
        if (const std::string d = field_of(l, "done"); !d.empty()) { load = atof(d.c_str()); year = atoi(field_of(l, "year").c_str()); loaded = true; }
    }
    if (season.ended(code)) season_done();
    while (newer.line(l)) {
        if (l.empty()) continue;
        newer_reply = l;
        if (const std::string d = field_of(l, "done"); !d.empty()) { update_load = atof(d.c_str()); update_share = kLoadShare; want_play = false; }
    }
    if (newer.ended(code)) newer_done();
    if (to_update && !busy() && !away && !connecting && !season.on()) put_update();
    while (connection.line(l)) if (connecting && !l.empty()) connected(l);
    if (connection.ended(code) && connecting) { connecting = false; link = Link::Unreachable; }
    if (game_run.ended(code)) game_over(code);
}

// ---- drawing ---------------------------------------------------------------------

void App::draw_photo(ImVec2 o, ImVec2 size)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 end = o + size;
    auto shade = [](float a) { return IM_COL32(20, 20, 20, (int)(a * 255)); };
    dl->AddRectFilled(o, end, shade(1));
    if (!photo) return;
    // Its lower quarter holds the logos of the disc's makers: that part stays below the edge.
    const float h = std::max(size.y * 1.36f, size.x * 9 / 16), w = h * 16 / 9;
    const ImVec2 at(o.x + (size.x - w) * .69f, o.y);
    dl->PushClipRect(o, end, true);
    dl->AddImage((ImTextureID)(intptr_t)photo, at, at + ImVec2(w, h));
    dl->PopClipRect();
    const float x1 = o.x + size.x * .38f, x2 = o.x + size.x * .75f, y = o.y + size.y * .55f;
    dl->AddRectFilledMultiColor(o, ImVec2(x1, end.y), shade(.95f), shade(.75f), shade(.75f), shade(.95f));
    dl->AddRectFilledMultiColor(ImVec2(x1, o.y), ImVec2(x2, end.y), shade(.75f), shade(.12f), shade(.12f), shade(.75f));
    dl->AddRectFilled(ImVec2(x2, o.y), end, shade(.12f));
    dl->AddRectFilledMultiColor(ImVec2(o.x, y), end, shade(0), shade(0), shade(.88f), shade(.88f));
}

void App::draw_play(ImVec2 o, ImVec2 size)
{
    draw_photo(o, size);
    const Dark dark;
    const float w = 260 * S, x = o.x + 40 * S;
    float y = o.y + size.y - 40 * S - 54 * S;
    const bool placing = to_update || (busy() && job == Job::Update), updating = placing || (online && update_load >= 0);
    const bool starting = (busy() && job == Job::Prepare) || connecting || want_play, loading = updating || (online && load >= 0);
    const bool lost = online && link == Link::Unreachable, old = online && link == Link::Old;

    const char* label = old ? "Open website" : lost || ((retry || update_failed) && !problem.empty() && online) ? "Try again" : starting && !loading ? "Starting" : "Play";
    const bool ready = !starting && !loading && !busy() && !(online && link == Link::Checking);
    if (button("play", ImVec2(x, y), ImVec2(w, 54 * S), label, Kind::Primary, ready, 19)) {
        if (old) SDL_OpenURL(web.c_str());
        else if (lost) look_up();
        else if (retry && !problem.empty() && online) { retry = false; catch_up(); }
        else if (update_failed && !problem.empty() && online) catch_up();
        else play();
    }
    if (std::exchange(enter, false)) jump(ready ? "play" : starting ? "t0" : "mode");
    if (ready) focus_on("play");
    if (update_failed && online && !web.empty() && !lost && !updating) {
        const std::string t = "Open website";
        if (button("site", ImVec2(x + w + 12 * S, y), ImVec2(button_width(t) + 18 * S, 54 * S), t, Kind::Quiet)) SDL_OpenURL(web.c_str());
    } else if (crashed) {
        const std::string t = "Create bug report";
        if (button("report", ImVec2(x + w + 12 * S, y), ImVec2(button_width(t) + 18 * S, 54 * S), t, Kind::Quiet, !busy())) report();
    }

    y -= 12 * S + 38 * S;
    ImGui::BeginDisabled(starting || placing);
    if (choice("mode", ImVec2(x, y), ImVec2(w, 38 * S), "Online", "Offline", &online)) {
        save("launcher", "online", online ? "1" : "0");
        problem.clear();
        crashed = retry = update_failed = false;
        if (online && (link == Link::Unreachable || (link == Link::Checking && asked.empty()))) look_up();
        else if (online && link == Link::In) catch_up();
    }
    focus_on("mode");
    ImGui::EndDisabled();

    std::string say;
    bool bad = true;
    const double done = !updating ? load : placing ? update_share + (1 - update_share) * program_frac * busy() : update_load * update_share;
    if (updating) { say = "Updating, " + std::to_string((int)(done * 100)) + "%"; bad = false; }
    else if (loading) { say = "Downloading season " + season_name(year) + ", " + std::to_string((int)(load * 100)) + "%"; bad = false; }
    else if (old) say = "This launcher is out of date. Download the new one.";
    else if (lost) say = std::string(kServer) + " is not reachable.";
    else if (!problem.empty()) say = problem;
    else if (crashed) say = "The game crashed.";
    if (say.empty()) return;
    if (loading) { y -= 26 * S; look::progress(ImVec2(x, y), w, done); y += 6 * S; }
    const float room = size.x - 80 * S;
    text(ImVec2(x, y - 16 * S - measure(say, 14, Font::Regular, room).y), say, 14, bad ? IM_COL32(0xf1, 0xa1, 0xa3, 255) : IM_COL32(0xcc, 0xcc, 0xcc, 255), Font::Regular, room);
}

void App::draw_home(ImVec2 o, ImVec2 size)
{
    struct Item { Tab tab; const char* id; const char* label; Icon icon; bool offline; };
    static constexpr Item kItems[] = { { Tab::Play, "t0", "Play", Icon::Play, false }, { Tab::Graphics, "t1", "Graphics", Icon::Screen, false },
                                       { Tab::Music, "t2", "Music", Icon::Music, false }, { Tab::Mods, "t3", "Mods", Icon::Folder, true },
                                       { Tab::Patches, "t4", "Game patches", Icon::Shield, true }, { Tab::Settings, "t5", "Settings", Icon::Gear, false },
                                       { Tab::Help, "t6", "Help", Icon::Info, false } };
    const float side = 190 * S;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    // LB and RB turn the menu's pages.
    if (const int d = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false); d && g.OpenPopupStack.empty()) {
        const int n = (int)std::size(kItems);
        int i = (int)tab;
        do i = (i + d + n) % n; while (kItems[i].offline && online);
        tab = kItems[i].tab;
        enter = true;
    }
    // Left and right lead between the menu and the page, wherever the two selected things are:
    // the general rule looks for a neighbour at the same height and finds none.
    const ImGuiDir way = g.NavMoveSubmitted ? g.NavMoveDir : ImGuiDir_None;
    bool in_menu = false;
    ImGui::GetWindowDrawList()->AddRectFilled(o, o + ImVec2(side, size.y), C.side);
    float y = o.y + 10 * S;
    const char* title = "";
    for (const Item& i : kItems) {
        if (i.offline && online) { if (tab == i.tab) tab = Tab::Play; continue; }
        if (menu_item(i.id, ImVec2(o.x, y), ImVec2(side, 40 * S), i.icon, i.label, tab == i.tab)) tab = i.tab;
        in_menu |= ImGui::IsItemFocused();
        focus_on(i.id);
        if (tab == i.tab) title = i.label;
        y += 40 * S;
    }
    const ImVec2 at = o + ImVec2(side, 0), in(size.x - side, size.y);
    if (in_menu && way == ImGuiDir_Right) { ImGui::NavMoveRequestCancel(); enter = true; }
    auto back_left = [&] {
        ImGuiWindow* w = ImGui::GetCurrentWindow();
        if (way != ImGuiDir_Left || in_menu || g.NavWindow != w) return;
        const ImRect from = ImGui::WindowRectRelToAbs(w, w->NavRectRel[ImGuiNavLayer_Main]);
        if (from.Min.x < at.x || from.Min.y < at.y) return;                 // the window's bar has its own row
        const ImGuiNavItemData& to = g.NavMoveResultLocal;
        if (to.ID && ImGui::WindowRectRelToAbs(w, to.RectRel).Min.x >= at.x) return;
        ImGui::NavMoveRequestCancel();
        jump(kItems[(int)tab].id);
    };
    if (tab == Tab::Play) { draw_play(at, in); back_left(); return; }
    if (std::exchange(enter, false)) jump("old");
    // Until these pages are here the old launcher has them.
    text(at + ImVec2(40 * S, 28 * S), title, 26, C.text, Font::Bold);
    text(at + ImVec2(40 * S, 72 * S), "Still in the old launcher.", 14, C.dim);
    const std::string t = "Open the old launcher";
    if (button("old", at + ImVec2(40 * S, 104 * S), ImVec2(button_width(t), 40 * S), t, Kind::Primary) && plat::start(dir / "NHLLauncher.exe", {}, dir)) quit = true;
    focus_on("old");
    back_left();
}

// The keyboard for a controller, inside the card.
float App::draw_keys(ImVec2 at, float width)
{
    static const char* const kCode[] = { "ABCDEFGH", "JKMNPQRS", "TUVWXYZ2", "3456789", nullptr };
    static const char* const kAddress[] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.:", nullptr };
    const bool code = step == Step::Code;
    const int cols = code ? 8 : 10;
    const float gap = 6 * S, k = (width - gap * (cols - 1)) / cols, h = 36 * S;
    float y = at.y;
    int n = 0;
    bool wipe = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft);
    for (const char* const* r = code ? kCode : kAddress; *r; r++, y += h + gap) {
        int col = 0;
        auto left = [&](int i) { return at.x + std::round(i * (k + gap)); };
        for (const char* c = *r; *c; c++, col++) {
            const float x = left(col), kw = left(col + 1) - gap - x;
            const std::string id = "k" + std::to_string(n++);
            if (button(id.c_str(), ImVec2(x, y), ImVec2(kw, h), std::string(1, *c), Kind::Quiet)) typed = code ? pairs(typed + *c) : typed + *c;
            focus_on(id.c_str());
        }
        if (!r[1] && button("wipe", ImVec2(left(col), y), ImVec2(at.x + width - left(col), h), "<", Kind::Quiet)) wipe = true;
    }
    if (wipe && !typed.empty()) { typed.pop_back(); if (code) typed = pairs(typed); }
    if (code && letters(typed) == 10) { keys = false; focus = "ok"; }
    return y - at.y + 10 * S;
}

void App::draw_sign(ImVec2 o, ImVec2 size)
{
    static float height = 0;                        // of the last frame; the text decides it
    const float w = 400 * S, pad = 32 * S, in = w - 2 * pad;
    const ImVec2 a(o.x + std::round((size.x - w) / 2), o.y + std::max(8 * S, std::round((size.y - height) / 2)));
    panel(a, a + ImVec2(w, height));
    ImVec2 p = a + ImVec2(pad, 26 * S);
    auto put = [&](const char* id, const char* label, Kind k, bool on = true) {
        const bool hit = button(id, p, ImVec2(in, 42 * S), label, k, on, 15);
        focus_on(id);
        p.y += 52 * S;
        return hit;
    };
    const Step now = step;
    const bool asking = !asked.empty() && asked != "signout" && now != Step::Browser;
    const char* title = now == Step::Browser ? "Continue in your browser" : now == Step::Code ? "Enter a code" : now == Step::Server ? "Server address" : "Sign in to Legacy Connected";
    text(p, title, 20, C.text, Font::Bold);
    p.y += 34 * S;
    std::string note = sign_error;
    if (note.empty() && now == Step::Code) {
        const size_t s = web.find("://");
        note = "Create one at " + (s == std::string::npos ? server : web.substr(s + 3)) + " under Account.";
    }
    if (note.empty() && now == Step::Server) note = "Ask the person who runs the server.";
    if (!note.empty()) p.y += text(p, note, 13, sign_error.empty() ? C.dim : C.error, Font::Regular, in).y + 4 * S;
    p.y += 10 * S;

    bool back = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (keys && back) { keys = back = false; focus = "field"; }
    switch (now) {
    case Step::Choose:
        if (put("browser", "Open browser", Kind::Primary, asked.empty())) { sign(Step::Browser); ask("link"); }
        if (put("code", "Enter a code", Kind::Quiet)) sign(Step::Code);
        back |= put("back", "Back", Kind::Quiet);
        if (back) { sign_error.clear(); go(Page::Home, "play"); }
        break;
    case Step::Browser:
        if (put("cancel", "Cancel", Kind::Quiet) || back) { account.stop(); asked.clear(); sign(Step::Choose); }
        break;
    case Step::Code:
    case Step::Server: {
        const bool code = now == Step::Code;
        bool send = false;
        const std::string was = typed;
        if (field("field", p, ImVec2(in, 44 * S), &typed, code ? "AB-CD-EF-GH-JK" : "lc.example.org", pad_used, code)) {
            if (pad_used) { keys = true; focus = "k0"; }
            else send = true;
        }
        if (focus == "field" && !pad_used) { focus.clear(); ImGui::SetKeyboardFocusHere(-1); }
        focus_on("field");
        if (typed != was) sign_error.clear();
        p.y += 60 * S;
        if (keys && pad_used) { p.y += draw_keys(p, in); }
        const bool full = code ? letters(typed) == 10 : !typed.empty();
        send |= put("ok", code ? "Sign in" : "Continue", Kind::Primary, full && !asking);
        if (send && full && !asking) {
            sign_error.clear();
            keys = false;
            if (code) ask("claim", { "-code", typed });
            else { server = typed; web.clear(); link = Link::Checking; ask("status"); }
        }
        if (put("back", "Back", Kind::Quiet) || back) {
            if (asking) { account.stop(); asked.clear(); }
            if (!code) server.clear();
            if (code) sign(Step::Choose);
            else go(Page::Home, "play");
        }
        break;
    }
    }
    height = p.y - a.y + pad - 10 * S;
}

// The right end of the window's bar: who is signed in. Returns the place it takes.
float App::draw_account(ImVec2 right)
{
    if (page != Page::Home) return 0;
    if (!name.empty()) {
        const ImVec2 at = right - ImVec2(34 * S, 17 * S);
        ImGui::SetCursorScreenPos(at);
        if (ImGui::InvisibleButton("me", ImVec2(34 * S, 34 * S), ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup("account");
        avatar(at + ImVec2(17 * S, 17 * S), name);
        ImGui::SetNextWindowPos(ImVec2(right.x - 200 * S, right.y + 28 * S));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C.panel);
        ImGui::PushStyleColor(ImGuiCol_Border, C.line);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8 * S);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S);
        if (ImGui::BeginPopup("account")) {
            const ImVec2 p = ImGui::GetCursorScreenPos(), row(200 * S, 40 * S);
            ImGui::Dummy(row);
            text(p + ImVec2(16 * S, (row.y - measure(name, 14).y) / 2), name, 14, C.text, Font::Bold);
            const ImVec2 q = p + ImVec2(0, row.y);
            ImGui::GetWindowDrawList()->AddLine(q, q + ImVec2(row.x, 0), C.line, S);
            ImGui::SetCursorScreenPos(q);
            const bool out = ImGui::InvisibleButton("out", row, ImGuiButtonFlags_EnableNav);
            ImGui::SetItemDefaultFocus();
            if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(q + ImVec2(S, S), q + row - ImVec2(S, S), C.hover, 7 * S, ImDrawFlags_RoundCornersBottom);
            text(q + ImVec2(16 * S, (row.y - measure("Sign out", 14).y) / 2), "Sign out", 14, C.text);
            if (out && !busy() && !connecting) { ImGui::CloseCurrentPopup(); sign_out(); }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        return 34 * S;
    }
    if (link == Link::Checking) return 0;
    const Dark dark;
    const std::string t = "Sign in";
    const ImVec2 sz(measure(t, 13, Font::Bold).x + 26 * S, 30 * S);
    if (button("signin", right - ImVec2(sz.x, sz.y / 2), sz, t, Kind::Quiet, !busy(), 13)) sign(server.empty() ? Step::Server : Step::Choose, sign_error);
    return sz.x;
}
