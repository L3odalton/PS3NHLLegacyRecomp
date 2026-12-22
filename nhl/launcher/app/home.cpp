// The start page, the sign-in and everything between the Play button and the game: the
// account (lcconnect status, link, claim, signout), the launcher's own update (lcconnect
// launcher), the season the server plays (lcconnect season) and the connection the game runs over (lcconnect itself).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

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
constexpr const char* kBind = "127.0.0.1";
constexpr double kLoadShare = .9;       // the download's part of an update

}  // namespace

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

namespace {
constexpr const char* kAgain = "Sign in again.";      // nothing went wrong, so not in red
// What the player reads for a code of lcconnect or the server.
std::string words(const std::string& code)
{
    if (code == "wrong_code") return "This code is wrong or has expired.";
    if (code == "too_many") return "Too many attempts. Wait a minute.";
    if (code == "timeout") return "Sign-in timed out.";
    if (code == "signed_out") return kAgain;
    if (code == "waiting") return "An admin has to approve your account first.";
    if (code == "blocked") return "Your account is blocked.";
    if (code == "unreachable") return std::string(kServer) + " is not reachable.";
    if (code == "bad_address") return "This is not a server address.";
    if (code == "no_server") return "There is no Legacy Connected server here.";
    if (code == "only_code") return "This server needs a code.";
    return "That did not work. Try again.";
}
}  // namespace
std::string App::words_for(const std::string& code) { return words(code); }
namespace {
bool about_account(const std::string& code) { return code == "signed_out" || code == "waiting" || code == "blocked"; }

}  // namespace
std::string season_name(int year)
{
    char b[16];
    snprintf(b, sizeof b, "%d-%02d", year, (year + 1) % 100);
    return b;
}
namespace {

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

// "1.2.3" to compare. The builds before 1.0 had one number only.
std::vector<int> numbers(const std::string& version)
{
    std::vector<int> out;
    std::istringstream s(version);
    for (std::string n; std::getline(s, n, '.');) out.push_back(atoi(n.c_str()));
    return out.size() > 1 ? out : std::vector<int>();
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

void App::save(const char* section, const char* key, const std::string& value)
{
    const std::wstring f = (dir / "nhl_settings.ini").wstring();
    Ini ini;
    if (!ini.load(f)) return;
    ini.set(section, key, value);
    ini.save(f, kIniHead);
}

void App::installed()
{
    enter_home();
    first_run = !server.empty() && online;
}

void App::enter_home()
{
    plat::first(dir / "Launcher.exe");      // right after setup we are the download, not the installed file
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    server = ini.get("online", "server");
    version = package::installed(dir).version;
    online = ini.get("launcher", "online", server.empty() ? "0" : "1") == "1";
    load_video();
    mods_read = false;
    enter_settings();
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
    if (const std::string b = field_of(reply, "server"); !b.empty()) base = b;
    if (cmd != "status") look_known();          // the names in it have changed
    if (in) name = field_of(reply, "name");
    if (cmd == "signout") return;
    if (cmd == "status") {
        const bool naming = page == Page::SignIn && step == Step::Server;
        link = in ? (code == "unreachable" ? Link::Unreachable : Link::In) : Link::Out;
        if (!in) { name.clear(); sign_error = about_account(code) ? words(code) : ""; }
        if (naming) {
            if (in || code.empty() || about_account(code)) {
                remember_server();
                server_was.clear();
                tab = Tab::Play;
                if (in) go(Page::Home, "play");
                else sign(Step::Choose, sign_error);
            } else {
                sign_error = words(code);
                server = server_was;
                focus = "field";
            }
        } else if (to_sign) sign(Step::Choose, sign_error);
        // The last step of the setup: signing in, unless this computer still is.
        else if (first_run && link == Link::Out && !about_account(code)) { sign(Step::Browser); ask("link"); return; }
        to_sign = first_run = false;
        if (link == Link::In) catch_up();
        return;
    }
    // link and claim
    first_run = false;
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
    leave_server();
    ask("signout");
}

// Nothing of the server that was set goes on.
void App::leave_server()
{
    season.stop();
    newer.stop();
    load = update_load = -1;
    update_there = season_there = getting = update_failed = retry = false;
    link = Link::Out;
    name.clear();
    sign_error.clear();
    problem.clear();
}

// ---- the launcher's update --------------------------------------------------------

// Does the server have another build of the launcher and the game? The player is told and
// decides; online there is no playing without it. If not, the season follows the same way.
void App::catch_up()
{
    if (newer.on()) { quiet = false; return; }      // what it finds is wanted now
    if (season.on() || to_update || (busy() && job == Job::Update)) return;
    problem.clear();
    update_failed = false;
    ask_newer();
}

void App::look_again()
{
    const bool front = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS, back = front && !in_front;
    in_front = front;
    const Uint64 since = SDL_GetTicks() - asked_newer;
    if (!(front || look_behind) || !(since > look_every || (back && since > 5000))) return;
    if (page != Page::Home || link != Link::In || waiting() || away || want_play || to_update || update_failed || retry) return;
    quiet = true;
    ask_newer();
}

void App::ask_newer()
{
    asked_newer = SDL_GetTicks();
    newer_reply.clear();
    if (!helper(newer, { "launcher", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "launcher"), "-id", package::installed(dir).id }, "update.log")) newer_done();
}

void App::get_update()
{
    if (getting || to_update || busy()) return;
    newer.stop();                   // a look that is still under way
    quiet = false;
    problem.clear();
    crashed = update_failed = false;
    getting = true;
    update_load = 0;
    newer_reply.clear();
    if (!helper(newer, { "launcher", "-load", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "launcher"), "-id", package::installed(dir).id }, "update.log")) newer_done();
}

// whats_new.txt: "<version> | <date>", then a line "- ..." for each thing that is new. before:
// the installed one, else what the server's update adds to it.
void App::read_news(bool before)
{
    std::vector<Release>& news = before ? history : this->news;
    news.clear();
    std::ifstream f(before ? dir / "whats_new.txt" : dir / "data" / "launcher" / "whats_new.txt");
    bool take = false;
    for (std::string l; std::getline(f, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.rfind("- ", 0) == 0) { if (take) news.back().items.push_back(l.substr(2)); continue; }
        const size_t bar = l.find(" | ");
        if (bar == std::string::npos) continue;
        if (before && news.size() == 20) break;
        take = before || numbers(l.substr(0, bar)) > numbers(version);
        if (take) news.push_back({ l.substr(0, bar), l.substr(bar + 3), {} });
    }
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
    const bool got = std::exchange(getting, false), playing = std::exchange(want_play, false);
    const bool unseen = std::exchange(quiet, false);
    update_load = -1;
    const std::string code = field_of(newer_reply, "code");
    if (field_of(newer_reply, "linked") == "true" && field_of(newer_reply, "error").empty()) {
        link = Link::In;
        update_there = field_of(newer_reply, "update") == "true";
        if (update_there && got) { to_update = true; return; }
        if (update_there) { newer_version = field_of(newer_reply, "version"); read_news(false); return; }
        want_play = playing && online;
        if (online && !unseen) look_season();
        return;
    }
    if (unseen && !about_account(code)) return;     // the next look may work, and Play asks too
    const bool told = turned_away(code, playing && online);
    if (got && !(told && online)) { update_failed = true; problem = code == "full" ? "The drive is full." : "The update failed."; }
    else if (!told && online) { retry = true; problem = words(code); }
}

void App::put_update()
{
    to_update = false;
    update_there = false;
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
    update_there = update_failed = true;
    problem = "The update failed.";
}

// ---- the season ------------------------------------------------------------------

// Is the server's season here? The player loads another one with the big button.
void App::look_season()
{
    if (season.on()) return;
    problem.clear();
    season_reply.clear();
    if (!helper(season, { "season", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "season") }, "season.log")) season_done();
}

void App::get_season()
{
    if (load >= 0) return;
    season.stop();                  // a look that is still under way
    problem.clear();
    crashed = retry = false;
    load = 0;
    season_reply.clear();
    if (!helper(season, { "season", "-load", "-watch-stdin", "-server", server, "-dir", plat::utf8(dir / "data" / "season") }, "season.log")) season_done();
}

void App::season_done()
{
    const bool got = std::exchange(load, -1) >= 0;
    const bool start = std::exchange(want_play, false);
    const std::string code = field_of(season_reply, "code");
    if (field_of(season_reply, "linked") == "true" && field_of(season_reply, "error").empty()) {
        link = Link::In;
        year = atoi(field_of(season_reply, "year").c_str());
        season_there = field_of(season_reply, "update") == "true";
        season_size = atof(field_of(season_reply, "size").c_str());
        if (season_there) return;
        save("launcher", "season_from", server);
        mods_read = false;
        if (start && online) prepare();
        return;
    }
    if (!turned_away(code, start)) { problem = code == "full" ? "The drive is full." : got ? "The download failed." : words(code); retry = true; }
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
// alone, offline from the player's own mods and the roster chosen there.
void App::prepare()
{
    if (busy()) return;
    run = stamp();
    job = Job::Prepare;
    work_error.clear();
    const std::wstring s = online ? (dir / "data" / "season").wstring() : L"";
    worker = std::thread([this, s, where = online ? base : ""] {
        const std::wstring at = dir.wstring();
        std::ofstream log(dir / "logs" / (run + ".launcher.log"), std::ios::binary);
        if (!where.empty()) log << "server: " << where << "\n";      // for the bug report
        std::string note;
        // The player's songs: without them the game still runs.
        songs_error = build_trax(at, &note);
        if (!songs_error.empty()) log << "songs: " << songs_error << "\n";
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
    if (!songs_error.empty()) music_error = "The EA Trax songs could not be added to the game. Details are in the logs folder.";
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
                  { "NHL_NET_FAST_POLL", "1000" /* µs: the game reads replies in small steps with long waits between */ },
                  { "NHL_GM_CONNECTED", "1" }, { "NHL_OT_REALTIME", "1" }, { "NHL_JERSEY_CAP", "1" },
                  { "NHL_TEAM32", "0" /* the season's own file turns it on */ }, { "NHL_STOCK_NAMES", "0" }, { "NHL_MORE_LEAGUES", "0" }, { "NHL_MORE_TEAMS", "0" } };
    // The server's roster offline needs none of the changes meant for the player's own.
    else if (active_roster(dir.wstring()) == kServerRoster && has_server_roster(dir.wstring()))
        s.env = { { "NHL_TEAM32", "0" }, { "NHL_STOCK_NAMES", "0" }, { "NHL_MORE_LEAGUES", "0" }, { "NHL_MORE_TEAMS", "0" } };
    // The others are played with the teams and the calendar of their season; a season.txt goes before this.
    else {
        const int y = active_roster_season(dir.wstring());
        s.env = { { "NHL_TEAM32", y >= kFirst32 ? "1" : "0" }, { "NHL_T32_SEASON", std::to_string(std::clamp(y, kFirst32, kLast32)) } };
    }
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

void App::poll_home()
{
    std::string l;
    int code = 0;
    while (account.line(l)) if (!l.empty()) reply = l;
    if (account.ended(code)) answered();
    while (season.line(l)) {
        if (l.empty()) continue;
        season_reply = l;
        if (const std::string d = field_of(l, "done"); !d.empty()) { load = atof(d.c_str()); year = atoi(field_of(l, "year").c_str()); }
    }
    if (season.ended(code)) season_done();
    while (newer.line(l)) {
        if (l.empty()) continue;
        newer_reply = l;
        if (const std::string d = field_of(l, "done"); !d.empty()) { update_load = atof(d.c_str()); }
    }
    if (newer.ended(code)) newer_done();
    if (to_update && !busy() && !away && !connecting && !season.on()) put_update();
    while (connection.line(l)) if (connecting && !l.empty()) connected(l);
    if (connection.ended(code) && connecting) { connecting = false; link = Link::Unreachable; }
    if (game_run.ended(code)) game_over(code);
    poll_settings();
    look_again();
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

namespace {
struct Item { App::Tab tab; const char* id; const char* label; Icon icon; bool offline; };
constexpr Item kItems[] = { { App::Tab::Play, "t0", "Play", Icon::Play, false }, { App::Tab::Graphics, "t1", "Graphics", Icon::Screen, false },
                            { App::Tab::Music, "t2", "Music", Icon::Music, false }, { App::Tab::Mods, "t3", "Rosters & mods", Icon::Folder, true },
                            { App::Tab::Settings, "t4", "Settings", Icon::Gear, false },
                            { App::Tab::Help, "t5", "Help", Icon::Info, false } };
}  // namespace

ImGuiDir pressed_way()
{
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    return g.NavMoveSubmitted ? g.NavMoveDir : ImGuiDir_None;
}

void App::zone(Area a)
{
    if (zoned) ImGui::PopItemFlag();
    zoned = a != Area::None;
    if (zoned) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, area != Area::None && a != area && pressed_way() != ImGuiDir_None);
}

// The edges of the areas: from the menu right into the page, from the page left into the menu
// and up into the window's bar, from the bar down into the page. B and Escape lead back to the
// menu. Up and down never leave the menu.
void App::navigate()
{
    if (area != Area::Page) stepped_back = false;
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    // The B that closes the avatar's menu is not also one for the page.
    const bool open = !g.OpenPopupStack.empty(), popup = std::exchange(had_popup, open) || open;
    if (page != Page::Home || area == Area::None || popup) return;
    const bool back = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    const ImGuiDir way = g.NavMoveResultLocal.ID || std::exchange(steered, false) ? ImGuiDir_None : pressed_way();
    if (area == Area::Menu && way == ImGuiDir_Right) enter = true;
    else if (area == Area::Page && std::exchange(stepped_back, false)) return;
    else if (area == Area::Page && way == ImGuiDir_Up) jump("theme");
    else if (area == Area::Bar && way == ImGuiDir_Down) enter = true;
    else if ((area == Area::Page && way == ImGuiDir_Left) || (area != Area::Menu && back)) jump(kItems[(int)tab].id);
}

void App::columns_begin()
{
    columns.clear();
    header.clear();
    at_column = -2;
    at_row = -1;
    columns_on = true;
    // In an open list (no area) the library's own up and down are right.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, area != Area::None && pressed_way() != ImGuiDir_None);
}

void App::columns_free()
{
    ImGui::PopItemFlag();
    columns_on = false;
}

void App::place(const char* id, int column)
{
    focus_on(id);
    if (column < 0) {
        if (ImGui::IsItemFocused()) { at_column = -1; at_row = (int)header.size(); }
        header.push_back(id);
        return;
    }
    if ((int)columns.size() <= column) columns.resize(column + 1);
    if (ImGui::IsItemFocused()) { at_column = column; at_row = (int)columns[column].size(); }
    columns[column].push_back(id);
}

void App::columns_end()
{
    if (!std::exchange(columns_on, false)) return;
    ImGui::PopItemFlag();
    const ImGuiDir way = pressed_way();
    if (at_column < -1 || way == ImGuiDir_None || area != Area::Page) return;
    if (at_column < 0) {
        const int n = at_row + (way == ImGuiDir_Right) - (way == ImGuiDir_Left);
        if (way == ImGuiDir_Up || n < 0) return;
        steered = true;
        if (way == ImGuiDir_Down) { if (!columns.empty()) jump(columns.back()[0]); }
        else if (n < (int)header.size()) jump(header[n]);
        return;
    }
    if (way == ImGuiDir_Up && !at_row && !header.empty()) { steered = true; jump(header[0]); return; }
    const int c = at_column + (way == ImGuiDir_Right) - (way == ImGuiDir_Left), r = at_row + (way == ImGuiDir_Down) - (way == ImGuiDir_Up);
    if (c < 0 || r < 0) return;     // the page's edge: navigate() goes on
    steered = true;
    if (c < (int)columns.size() && r < (int)columns[at_column].size()) jump(columns[c][std::min(r, (int)columns[c].size() - 1)]);
}

namespace {
std::string megabytes(double n)
{
    char b[32];
    if (n >= 1e9) snprintf(b, sizeof b, "%.1f GB", n / 1e9);
    else snprintf(b, sizeof b, "%.0f MB", std::max(1.0, n / 1e6));
    return b;
}
}  // namespace

void App::draw_play(ImVec2 o, ImVec2 size)
{
    draw_photo(o, size);
    const Dark dark;
    look::wordmark(o + ImVec2(40 * S, 40 * S));
    const float w = 260 * S, x = o.x + 40 * S;
    float y = o.y + size.y - 40 * S - 54 * S;
    const bool placing = to_update || (busy() && job == Job::Update), updating = placing || update_load >= 0;
    const bool starting = (busy() && job == Job::Prepare) || connecting || want_play, loading = online && load >= 0;
    const bool lost = online && link == Link::Unreachable, old = online && link == Link::Old;
    const bool failed = update_failed && !problem.empty() && !updating, offer = update_there && !updating && !update_failed;
    const bool fetch = online && season_there && !loading && !offer;
    const bool again = lost || (online && (failed || (retry && !problem.empty())));

    const char* label = old ? "Open website" : again ? "Try again" : online && offer ? "Update" : fetch ? "Download" : starting && !loading ? "Starting" : "Play";
    // Offline the game can be played while an update is loaded; it is put in place afterwards.
    const bool ready = !starting && !loading && !busy() && !placing && !(online && (updating || link == Link::Checking));
    if (button("play", ImVec2(x, y), ImVec2(w, 54 * S), label, Kind::Primary, ready, 19)) {
        if (old) SDL_OpenURL(web.c_str());
        else if (lost) look_up();
        else if (online && (failed || offer)) get_update();
        else if (fetch) get_season();
        else if (again) { retry = false; season_there ? get_season() : catch_up(); }
        else play();
    }
    if (std::exchange(enter, false)) jump(ready ? "play" : starting || placing ? kItems[0].id : "mode");
    if (ready) focus_on("play");
    float bx = x + w + 12 * S;
    auto beside = [&](const char* id, const char* t, bool on = true) {
        const float bw = button_width(t) + 18 * S;
        const bool hit = button(id, ImVec2(bx, y), ImVec2(bw, 54 * S), t, Kind::Quiet, on);
        focus_on(id);
        bx += bw + 12 * S;
        return hit;
    };
    if (failed && !lost) {
        if (!online && beside("again", "Try again", !starting && !busy())) get_update();
        if (!web.empty() && beside("site", "Open website")) SDL_OpenURL(web.c_str());
    } else if (crashed) {
        if (beside("report", "Report a problem")) { tab = Tab::Help; jump("note"); }
    } else if (offer && !lost && !old) {
        if (!online && beside("update", "Update", !starting && !busy())) get_update();
        if (!news.empty() && beside("news", "What's new", !starting)) { past = false; go(Page::News, "update"); }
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
    const double done = !updating ? load : placing ? kLoadShare + (1 - kLoadShare) * program_frac * busy() : update_load * kLoadShare;
    if (updating) { say = "Updating, " + std::to_string((int)(done * 100)) + "%"; bad = false; }
    else if (loading) { say = "Downloading season " + season_name(year) + ", " + std::to_string((int)(load * 100)) + "%"; bad = false; }
    else if (old) say = "This launcher is out of date. Download the new one.";
    else if (lost) say = std::string(kServer) + " is not reachable.";
    else if (!problem.empty()) say = problem;
    else if (crashed) say = "The game crashed.";
    else if (offer) { say = "Version " + newer_version + " is available."; bad = false; }
    else if (fetch) { say = "Season " + season_name(year) + ", " + megabytes(season_size); bad = false; }
    if (say.empty()) return;
    if (updating || loading) { y -= 26 * S; look::progress(ImVec2(x, y), w, done); y += 6 * S; }
    const float room = size.x - 80 * S;
    text(ImVec2(x, y - 16 * S - measure(say, 14, Font::Regular, room).y), say, 14, bad ? IM_COL32(0xf1, 0xa1, 0xa3, 255) : IM_COL32(0xcc, 0xcc, 0xcc, 255), Font::Regular, room);
}

// What a window and those inside of it have drawn from that corner on, moved and see-through.
static void fade(ImGuiWindow* w, int first, float alpha, ImVec2 by)
{
    for (int i = first; i < w->DrawList->VtxBuffer.Size; i++) {
        ImDrawVert& v = w->DrawList->VtxBuffer[i];
        v.pos = v.pos + by;
        const ImU32 a = (ImU32)((v.col >> IM_COL32_A_SHIFT & 0xFF) * alpha);
        v.col = (v.col & ~IM_COL32_A_MASK) | a << IM_COL32_A_SHIFT;
    }
    for (ImGuiWindow* c : w->DC.ChildWindows) fade(c, 0, alpha, by);
}

void App::draw_home(ImVec2 o, ImVec2 size)
{
    const float side = 190 * S;
    reading = false;
    frame_start = SDL_GetTicks();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    // LB and RB turn the menu's pages.
    if (const int d = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false); d && g.OpenPopupStack.empty()) {
        const int n = (int)std::size(kItems);
        int i = (int)tab;
        do i = (i + d + n) % n; while (kItems[i].offline && online);
        tab = kItems[i].tab;
        if (area == Area::Menu) jump(kItems[i].id);
        else enter = true;
    }
    ImGui::GetWindowDrawList()->AddRectFilled(o, o + ImVec2(side, size.y), C.side);
    float y = o.y + 10 * S;
    zone(Area::Menu);
    for (const Item& i : kItems) {
        if (i.offline && online) { if (tab == i.tab) tab = Tab::Play; continue; }
        if (menu_item(i.id, ImVec2(o.x, y), ImVec2(side, 40 * S), i.icon, i.label, tab == i.tab)) {
            tab = i.tab;
            view = View::Main;
            music_error.clear();
            focus.clear();
            if (!ImGui::IsMouseReleased(0)) enter = true;   // A and Enter go into the page
        }
        if (ImGui::IsItemFocused() && g.NavJustMovedToId == ImGui::GetItemID()) {
            tab = i.tab;            // the page follows the selection, which stays here:
            focus.clear();          // no button that was still to get it takes it now
        }
        focus_on(i.id);
        y += 40 * S;
    }
    const ImVec2 at = o + ImVec2(side, 0), in(size.x - side, size.y);
    if (tab == Tab::Music ? view == View::Servers || view == View::RemoveMod : view != (tab == Tab::Settings ? View::Servers : tab == Tab::Mods ? View::RemoveMod : View::Main)) view = View::Main;
    if (tab != Tab::Music) music_read = -1;
    if (tab != shown_tab) {
        shown_tab = tab;
        keys = false;
        fresh.clear();
        if (tab == Tab::Settings || tab == Tab::Help) enter_settings();
    }
    // A page comes in from the side its menu row lies on, what is inside of one from the right.
    if (tab != drawn_tab || view != drawn_view) {
        turn = tab != drawn_tab ? ImVec2(0, tab > drawn_tab ? 1.0f : -1.0f) : ImVec2(view == View::Main ? -1.0f : 1.0f, 0);
        turned = frame_start;
        drawn_tab = tab;
        drawn_view = view;
    }
    ImDrawList* list = ImGui::GetWindowDrawList();
    const int first = list->VtxBuffer.Size;
    zone(Area::Page);
    switch (tab) {
    case Tab::Play: draw_play(at, in); break;
    case Tab::Graphics: draw_graphics(at, in); break;
    case Tab::Music: draw_music(at, in); break;
    case Tab::Mods: draw_mods(at, in); break;
    case Tab::Help: draw_help(at, in); break;
    case Tab::Settings: if (view == View::Servers) draw_servers(at, in); else draw_settings(at, in); break;
    }
    zone(Area::None);
    if (turning()) {
        const float left = 1 - (float)(frame_start - turned) / kTurn, rest = left * left * left;
        // The photo reaches the edges and has shades on it: it stays in place, under a cover that goes.
        if (tab == Tab::Play) list->AddRectFilled(at, at + in, (C.bg & ~IM_COL32_A_MASK) | (ImU32)(255 * rest) << IM_COL32_A_SHIFT);
        else fade(ImGui::GetCurrentWindow(), first, 1 - rest, turn * (16 * S * rest));
    }
}

// What is new since the installed version, or was up to it; newest first.
void App::draw_news(ImVec2 o, ImVec2 size)
{
    const std::vector<Release>& news = past ? history : this->news;
    const float w = std::min(600 * S, size.x - 40 * S), pad = 32 * S, in = w - 2 * pad, item = in - 18 * S;
    float need = 0;
    for (const Release& r : news) {
        need += 34 * S;
        for (const std::string& i : r.items) need += measure(i, 14, Font::Regular, item).y + 6 * S;
        need += 14 * S;
    }
    const float around = 26 * S + 44 * S + 16 * S + 42 * S + pad, list = std::min(need, size.y - around - 32 * S), h = around + list;
    const ImVec2 a(o.x + std::round((size.x - w) / 2), o.y + std::round((size.y - h) / 2));
    panel(a, a + ImVec2(w, h));
    text(a + ImVec2(pad, 26 * S), "What's new", 20, C.text, Font::Bold);

    ImGui::SetCursorScreenPos(a + ImVec2(pad, 70 * S));
    ImGui::BeginChild("news", ImVec2(in + 14 * S, list), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
    // The two buttons are side by side, so up and down are free for the text.
    const int turn = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown) || ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1
                   : ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp) || ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -1 : 0;
    if (turn) ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + turn * 60 * S, 0.0f, ImGui::GetScrollMaxY()));
    ImVec2 p = ImGui::GetCursorScreenPos();
    for (const Release& r : news) {
        text(p, "Version " + r.version, 14, C.text, Font::Bold);
        text(ImVec2(p.x + in - measure(r.date, 14).x, p.y), r.date, 14, C.dim);
        p.y += 34 * S;
        for (const std::string& i : r.items) {
            ImGui::GetWindowDrawList()->AddCircleFilled(p + ImVec2(5 * S, 10 * S), 2 * S, C.text);
            p.y += text(p + ImVec2(18 * S, 0), i, 14, C.text, Font::Regular, item).y + 6 * S;
        }
        p.y += 14 * S;
    }
    ImGui::Dummy(ImVec2(1, need));
    ImGui::EndChild();

    const float half = (in - 12 * S) / 2, y = a.y + h - pad - 42 * S;
    if (!past && button("update", ImVec2(a.x + pad, y), ImVec2(half, 42 * S), "Update", Kind::Primary, !busy(), 15)) { go(Page::Home, "play"); get_update(); }
    if (!past) focus_on("update");
    const bool back = button("back", ImVec2(a.x + pad + (past ? 0 : half + 12 * S), y), ImVec2(past ? in : half, 42 * S), "Back", Kind::Quiet, true, 15);
    focus_on("back");
    if (back || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) go(Page::Home, "news");
}

// The keyboard for a controller, inside the card.
float App::draw_keys(ImVec2 at, float width)
{
    static const char* const kCode[] = { "ABCDEFGH", "JKMNPQRS", "TUVWXYZ2", "3456789", nullptr };
    static const char* const kName[] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm&'", nullptr };
    static const char* const kAddress[] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.:", nullptr };
    static const char* const kText[] = { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.", nullptr };
    const bool title = page == Page::Home, prose = title && tab == Tab::Help, code = !title && step == Step::Code;     // title: a playlist's name
    const int cols = code ? 8 : 10;
    const float gap = 6 * S, k = (width - gap * (cols - 1)) / cols, h = 36 * S;
    float y = at.y;
    int n = 0;
    bool wipe = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft);
    for (const char* const* r = code ? kCode : prose ? kText : title ? kName : kAddress; *r; r++, y += h + gap) {
        int col = 0;
        auto left = [&](int i) { return at.x + std::round(i * (k + gap)); };
        for (const char* c = *r; *c; c++, col++) {
            const float x = left(col), kw = left(col + 1) - gap - x;
            const std::string id = "k" + std::to_string(n++);
            if (button(id.c_str(), ImVec2(x, y), ImVec2(kw, h), std::string(1, *c), Kind::Quiet)) typed = code ? pairs(typed + *c) : typed + (title && (typed.empty() || (prose ? typed.size() > 1 && typed.compare(typed.size() - 2, 2, ". ") == 0 : typed.back() == ' ')) ? (char)std::toupper(*c) : *c);
            focus_on(id.c_str());
        }
        if (!r[1] && button("wipe", ImVec2(left(col), y), ImVec2(at.x + width - left(col), h), "<", Kind::Quiet)) wipe = true;
    }
    if (title) {
        if (button("space", ImVec2(at.x, y), ImVec2(width, h), "Space", Kind::Quiet) && !typed.empty()) typed += ' ';
        y += h + gap;
    }
    if (wipe && !typed.empty()) {
        while (typed.size() > 1 && ((unsigned char)typed.back() & 0xC0) == 0x80) typed.pop_back();      // the rest of a letter
        typed.pop_back(); if (code) typed = pairs(typed); }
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
    if (!note.empty()) p.y += text(p, note, 13, sign_error.empty() || sign_error == kAgain ? C.dim : C.error, Font::Regular, in).y + 4 * S;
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
        if (put("cancel", first_run ? "Skip" : "Cancel", Kind::Quiet) || back) {
            account.stop();
            asked.clear();
            if (std::exchange(first_run, false)) {      // not now: offline the game runs without an account
                online = false;
                save("launcher", "online", "0");
                go(Page::Home, "play");
            } else sign(Step::Choose);
        }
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
            else { leave_server(); server = typed; web.clear(); base.clear(); link = Link::Checking; ask("status"); }
        }
        if (put("back", "Back", Kind::Quiet) || back) {
            if (asking) { account.stop(); asked.clear(); }
            if (code) sign(Step::Choose);
            else {
                server = server_was;
                go(Page::Home, server.empty() ? "play" : "add");
                if (!server.empty()) look_up();     // from the list of servers, which is there again
                server_was.clear();
            }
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
        ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_WHITE);
        const bool hit = ImGui::InvisibleButton("me", ImVec2(34 * S, 34 * S), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        if (hit) ImGui::OpenPopup("account");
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
            ImVec2 q = p;
            bool top = true;
            auto entry = [&](const char* id, const char* label, bool last) {
                q.y += row.y;
                if (top) ImGui::GetWindowDrawList()->AddLine(q, q + ImVec2(row.x, 0), C.line, S);
                ImGui::SetCursorScreenPos(q);
                const bool hit = ImGui::InvisibleButton(id, row, ImGuiButtonFlags_EnableNav);
                if (top) ImGui::SetItemDefaultFocus();
                if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(q + ImVec2(S, S), q + row - ImVec2(S, S), C.hover, 7 * S, last ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersNone);
                text(q + ImVec2(16 * S, (row.y - measure(label, 14).y) / 2), label, 14, C.text);
                top = false;
                return hit;
            };
            if (const std::string& site = web.empty() ? base : web; !site.empty() && entry("site", "Open website", false)) { ImGui::CloseCurrentPopup(); SDL_OpenURL(site.c_str()); }
            if (entry("out", "Sign out", true) && !busy() && !connecting) { ImGui::CloseCurrentPopup(); sign_out(); }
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
