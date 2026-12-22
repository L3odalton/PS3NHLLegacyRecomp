// The page Mods, only there offline: what is in <install>\mods and in which order it counts
// (../installer.cpp, ../mod_import.cpp), and the roster the game is played with. The season
// belongs to the roster: a mod or the server's roster brings its own.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <utility>

#include "../ini.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"
#include "plat.h"

using namespace look;
namespace fs = std::filesystem;

namespace {
constexpr int kFirst = 2021;            // [game] team32_season knows six seasons from here on
const std::vector<const char*> kSeasons = { "2015-16", "2021-22", "2022-23", "2023-24", "2024-25", "2025-26", "2026-27" };

std::string files_text(int n)
{
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ",");
    return s + (n == 1 ? " file" : " files");
}

// What the player reads for an error of import_mod.
std::string import_error(const std::string& e)
{
    auto has = [&](const char* s) { return e.find(s) != std::string::npos; };
    if (has("extract ")) return "Unpack .rar and .7z files first, then add the folder.";
    if (has("no game files")) return "This is not a mod for NHL Legacy.";
    if (has("no game file is called") || has("game files. Put it")) return "It is not clear which game file this replaces. Put it in a folder laid out like the game.";
    return "The mod could not be added. Details are in the logs folder.";
}

// Is there a save of a mode with its own copy of the league (Be a GM and the like)? The kinds
// left out are the profile, rosters, the online roster, hockey cards and AI data.
bool league_saves(const fs::path& dir)
{
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    fs::path user = plat::from_utf8(ini.get("paths", "user", "user"));
    if (user.is_relative()) user = dir / user;
    const std::string title = save_title_id(dir.wstring());
    std::error_code ec;
    for (fs::directory_iterator it(user / "gamedata" / "dev_hdd0" / "home" / "00000001" / "savedata", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = plat::utf8(it->path().filename());
        if (n.size() < title.size() + 4 || n.rfind(title, 0) != 0) continue;
        const std::string kind = n.substr(title.size(), 2);
        if (kind != "00" && kind != "02" && kind != "03" && kind != "08" && kind != "13") return true;
    }
    return false;
}
}  // namespace

void App::read_mods()
{
    mods_read = true;
    const std::wstring at = dir.wstring();
    mods = list_mods(at);
    server_there = has_server_roster(at);
    server_year = server_there ? season_year((dir / "data" / "season").wstring()) : 0;
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    roster = ini.get("launcher", "roster");
    season_from = ini.get("launcher", "season_from", server.c_str());
    own_season = ini.get("game", "team32", "0") == "1" ? std::clamp(atoi(ini.get("game", "team32_season", "2026").c_str()), kFirst, kFirst + 5) : 0;
    // One that is gone: the game takes the player's own (apply_roster).
    const bool there = roster == kServerRoster ? server_there : std::any_of(mods.begin(), mods.end(), [&](const ModInfo& m) { return m.roster && m.name == roster; });
    if (!there) roster.clear();
}

// The year of the season that the roster or a mod brings; 0: the player chooses.
int App::brought_season() const
{
    if (roster == kServerRoster && server_year) return server_year;
    for (const ModInfo& m : mods) if (m.enabled && m.season) return m.season;
    return 0;
}

// Runs a change of the page and looks whether it takes the 32 teams away.
void App::change_mods(const std::function<void()>& what)
{
    const bool had = brought_season() || own_season;
    what();
    const bool has = brought_season() || own_season;
    if (has) fewer_teams = false;
    else if (had) fewer_teams = league_saves(dir);
}

void App::set_mod(ModInfo& m, bool on)
{
    m.enabled = on;
    set_mod_enabled(dir.wstring(), m.name, on);
    if (!on && roster == m.name) set_active_roster(dir.wstring(), roster = "");
}

void App::choose_roster(const std::string& r)
{
    if (r == roster) return;
    for (ModInfo& m : mods) if (m.name == r && !m.enabled) set_mod(m, true);        // its files belong to it
    set_active_roster(dir.wstring(), roster = r);
}

void App::save_order()
{
    std::vector<std::string> names;
    for (const ModInfo& m : mods) names.push_back(m.name);
    set_mod_order(dir.wstring(), names);
}

void App::add_mods(const std::vector<path>& what)
{
    if (locked() || what.empty()) return;
    mods_error.clear();
    grabbed.clear();
    job = Job::Mods;
    work_error.clear();
    program_frac = 0;
    progress.cancel = false;
    worker = std::thread([this, what] {
        std::ofstream log(dir / "logs" / "mods.log", std::ios::app);
        for (const path& p : what) {
            std::string note;
            program_frac = 0;
            const std::string e = import_mod(dir.wstring(), p.wstring(), &program_frac, &progress.cancel, &note);
            log << plat::utf8(p.filename()) << ": " << (e.empty() ? note : "ERROR: " + e) << "\n";
            if (!e.empty()) work_error = import_error(e);
        }
        work_done = true;
    });
}

void App::mods_done()
{
    mods_error = work_error;
    mods_read = false;
}

void App::draw_mods(ImVec2 o, ImVec2 size)
{
    static bool front = false;          // the folder may have changed while another window was in front
    const bool now_front = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS;
    if (now_front && !std::exchange(front, now_front) && grabbed.empty()) mods_read = false;
    front = now_front;
    if (!mods_read && !busy()) read_mods();

    ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool removing = view == View::RemoveMod;
    const bool back = g.OpenPopupStack.empty() && !had_popup && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false));
    auto leave = [&] { show(View::Main, "m/" + doomed); };
    if (back && !grabbed.empty()) {
        stepped_back = true;
        jump("h/" + grabbed);
        mods.swap(before_grab);
        grabbed.clear();
    } else if (back && removing && (!ImGui::GetIO().NavVisible || (area != Area::Menu && area != Area::Bar))) {
        stepped_back = true;
        leave();
        jumping = true;
    }
    if (std::exchange(enter, false)) jump(removing ? "no" : mods.empty() ? "addzip" : "m/" + mods[0].name);

    ImGui::SetCursorScreenPos(o);
    ImGui::PushID(removing);
    ImGui::BeginChild("mods", size, ImGuiChildFlags_NavFlattened);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float room = size.x - 80 * S, gap = 16 * S, rh = 50 * S, pad = 16 * S, bh = 32 * S;
    const bool two = room >= 600 * S;
    const float w = std::min(two ? std::floor((room - gap) / 2) : room, 520 * S), wide = two ? 2 * w + gap : w;
    ImVec2 p = at + ImVec2(0, 52 * S);
    float bottom = p.y;
    removable = false;

    if (removing) {
        text(at, cut("Remove " + doomed + "?", 26, wide), 26, C.text, Font::Bold);
        const auto m = std::find_if(mods.begin(), mods.end(), [&](const ModInfo& x) { return x.name == doomed; });
        if (m != mods.end()) text(p, files_text(m->files), 14, C.dim);
        p.y += 36 * S;
        const float bw = button_width("Remove");
        if (button("yes", p, ImVec2(bw, bh), "Remove", Kind::Primary, !locked()) && m != mods.end()) {
            const size_t i = m - mods.begin();
            change_mods([&] {
                if (!plat::recycle(dir / "mods" / plat::from_utf8(doomed))) { mods_error = "This mod could not be removed."; return; }
                if (roster == doomed) set_active_roster(dir.wstring(), roster = "");
                mods.erase(mods.begin() + i);
                save_order();
            });
            show(View::Main, mods.empty() ? "addzip" : "m/" + mods[std::min(i, mods.size() - 1)].name);
            jumping = !ImGui::IsMouseReleased(0);
        }
        focus_on("yes");
        if (button("no", p + ImVec2(bw + 10 * S, 0), ImVec2(button_width("Cancel"), bh), "Cancel", Kind::Quiet)) leave();
        focus_on("no");
        ImGui::EndChild();
        ImGui::PopID();
        return;
    }

    auto line = [&](ImVec2 a) { dl->AddLine(a + ImVec2(pad, 0), a + ImVec2(w - pad, 0), C.line, S); };
    auto two_lines = [&](ImVec2 a, const std::string& name, const std::string& more, float width) {
        text(a + ImVec2(0, 6 * S), cut(name, 14, width), 14, C.text);
        text(a + ImVec2(0, 27 * S), cut(more, 12, width), 12, C.dim);
    };
    const bool free = !locked();

    text(at, "Mods", 26, C.text, Font::Bold);
    columns_begin();
    const float fw = button_width("Add folder"), zw = button_width("Add zip");
    if (button("addzip", at + ImVec2(wide - fw - zw - 10 * S, 0), ImVec2(zw, bh), "Add zip", Kind::Quiet, free)) choose(Pick::Mod);
    place("addzip", -1);
    if (button("addfolder", at + ImVec2(wide - fw, 0), ImVec2(fw, bh), "Add folder", Kind::Quiet, free)) choose(Pick::ModFolder);
    place("addfolder", -1);
    if (busy() && job == Job::Mods) {
        const std::string t = "Adding, " + std::to_string((int)(program_frac * 100)) + "%";
        text(at + ImVec2(wide - fw - zw - 26 * S - measure(t, 14).x, (bh - measure(t, 14).y) / 2), t, 14, C.dim);
    }
    if (!mods_error.empty()) p.y += text(p, mods_error, 14, C.error, Font::Regular, wide).y + 14 * S;

    // ---- the mods; the upper one wins
    text(p, "Installed", 14, C.text, Font::Bold);
    const ImVec2 q = p + ImVec2(0, 28 * S);
    const float h = std::max<size_t>(1, mods.size()) * rh;
    panel(q, q + ImVec2(w, h));
    if (drag.x >= 0) dl->AddRect(q, q + ImVec2(w, h), C.accent, 12 * S, 0, 2 * S);
    if (mods.empty()) text(q + ImVec2(pad, (rh - measure("No mods", 14).y) / 2), "No mods", 14, C.dim);
    int from = -1, to = -1, gone = -1;
    static bool moved = false;          // by the mouse, not saved yet
    // X when it is let go: while it is down the library takes the selection away.
    static std::string aimed;
    const bool x_down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceLeft), x_up = ImGui::IsKeyReleased(ImGuiKey_GamepadFaceLeft);
    const std::string aim = x_up ? aimed : "";
    if (!x_down) aimed.clear();
    ImGui::BeginDisabled(!free);
    for (int i = 0; i < (int)mods.size(); i++) {
        ModInfo& m = mods[i];
        const ImVec2 a = q + ImVec2(0, i * rh), x = a + ImVec2(w - pad - 8 * S, rh / 2);
        if (i) line(a);
        if (aim == m.name) gone = i;
        auto aim_at = [&] {
            if (!ImGui::IsItemFocused() || !grabbed.empty()) return;
            removable = true;
            if (!x_down) aimed = m.name;
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) gone = i;
        };

        const std::string hid = "h/" + m.name, mid = "m/" + m.name;
        ImGui::SetCursorScreenPos(a + ImVec2(9 * S, 10 * S));
        if (grabbed == m.name) ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_BLACK_TRANS);     // the frame is around the row then
        const bool hit = ImGui::InvisibleButton(hid.c_str(), ImVec2(20 * S, rh - 20 * S), ImGuiButtonFlags_EnableNav);
        if (grabbed == m.name) ImGui::PopStyleColor();
        place(hid.c_str(), 0);
        aim_at();
        const bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(0);
        if (held) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const int row = std::clamp((int)std::floor((mouse.y - q.y) / rh), 0, (int)mods.size() - 1);
            if (row != i) { from = i; to = row; moved = true; }
            if (mouse.y > o.y + size.y - 30 * S) ImGui::SetScrollY(ImGui::GetScrollY() + 6 * S);
            if (mouse.y < o.y + 30 * S) ImGui::SetScrollY(ImGui::GetScrollY() - 6 * S);
        } else if (hit && !ImGui::IsMouseReleased(0)) {
            if (grabbed.empty()) { grabbed = m.name; before_grab = mods; }
            else { grabbed.clear(); save_order(); }
        }
        const bool lifted = held || grabbed == m.name;
        if (lifted) dl->AddRectFilled(a + ImVec2(6 * S, 4 * S), a + ImVec2(w - 6 * S, rh - 4 * S), C.hover, 4 * S);
        if (grabbed == m.name) dl->AddRect(a + ImVec2(6 * S, 4 * S), a + ImVec2(w - 6 * S, rh - 4 * S), ImGui::GetColorU32(ImGuiCol_NavCursor), 4 * S, 0, 2 * S);
        const ImU32 dots = lifted || ImGui::IsItemHovered() ? C.text : C.dim;
        for (int k = 0; k < 6; k++) dl->AddCircleFilled(a + ImVec2(16.5f * S + (k % 2) * 5 * S, rh / 2 + (k / 2 - 1) * 5 * S), 1.6f * S, dots);

        two_lines(a + ImVec2(38 * S, 0), m.name, files_text(m.files) + (m.roster ? ", roster" : ""), w - 38 * S - pad - 80 * S);
        bool on = m.enabled;
        const float left = 38 * S, right = pad + 28 * S;
        if (toggle(mid.c_str(), a + ImVec2(left, 4 * S), ImVec2(w - left - right, rh - 8 * S), &on)) change_mods([&] { set_mod(m, on); });
        place(mid.c_str(), 1);
        aim_at();

        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::SetCursorScreenPos(x - ImVec2(14 * S, 14 * S));
        if (ImGui::InvisibleButton(("x/" + m.name).c_str(), ImVec2(28 * S, 28 * S))) gone = i;
        ImGui::PopItemFlag();
        cross(x, ImGui::IsItemHovered());
    }
    ImGui::EndDisabled();
    if (moved && !ImGui::IsMouseDown(0)) { moved = false; save_order(); }
    bottom = q.y + h;

    // ---- the roster
    const int column = two ? 2 : 1;
    const ImVec2 r = two ? p + ImVec2(w + gap, 0) : ImVec2(p.x, bottom + 24 * S);
    text(r, "Roster", 14, C.text, Font::Bold);
    struct Choice { std::string id, name, more; };
    std::vector<Choice> all = { { "", "My roster", "Saved in the game" } };
    if (server_there) all.push_back({ kServerRoster, server_year ? "NHL " + season_name(server_year) : "Server roster", season_from });
    for (const ModInfo& m : mods) if (m.roster) all.push_back({ m.name, m.name, "Mod" });
    ImVec2 a = r + ImVec2(0, 28 * S);
    panel(a, a + ImVec2(w, (all.size() + 1) * rh));
    // In one column the handles' column goes on below the list, too.
    auto put = [&](const char* id) {
        place(id, column);
        if (two || mods.empty()) return;
        columns[0].push_back(id);
    };
    ImGui::BeginDisabled(!free);
    std::string take = roster;
    for (size_t i = 0; i < all.size(); i++, a.y += rh) {
        const std::string id = "r" + std::to_string(i);
        const ImVec2 in(6 * S, 4 * S), dot = a + ImVec2(pad + 9 * S, rh / 2);
        const bool now = all[i].id == roster;
        if (i) line(a);
        ImGui::SetCursorScreenPos(a + in);
        if (ImGui::InvisibleButton(id.c_str(), ImVec2(w, rh) - in * 2, ImGuiButtonFlags_EnableNav)) take = all[i].id;
        put(id.c_str());
        if (ImGui::IsItemHovered()) dl->AddRectFilled(a + in, a + ImVec2(w, rh) - in, C.hover, 4 * S);
        dl->AddCircle(dot, 8.5f * S, now ? C.accent : C.dim, 0, now ? 1.5f * S : S);
        if (now) dl->AddCircleFilled(dot, 4.5f * S, C.accent);
        two_lines(a + ImVec2(pad + 30 * S, 0), all[i].name, all[i].more, w - 2 * pad - 30 * S);
    }
    line(a);
    const int brought = brought_season();
    two_lines(a + ImVec2(pad, 0), "Season", brought || own_season ? "32 teams" : "30 teams", w - 2 * pad - 130 * S);
    if (brought) {
        const std::string t = season_name(brought);
        text(a + ImVec2(w - pad - measure(t, 14).x, (rh - measure(t, 14).y) / 2), t, 14, C.dim);
    } else {
        const ImVec2 box(116 * S, bh);
        const int now = own_season ? own_season - kFirst + 1 : 0;
        if (const int n = dropdown("season", a + ImVec2(w - pad - box.x, (rh - box.y) / 2), box, kSeasons[now], kSeasons, now); n >= 0 && n != now)
            change_mods([&] {
                own_season = n ? kFirst + n - 1 : 0;
                save("game", "team32", n ? "1" : "0");
                if (n) save("game", "team32_season", std::to_string(own_season));
            });
        put("season");
    }
    a.y += rh;
    ImGui::EndDisabled();
    if (take != roster) change_mods([&] { choose_roster(take); });
    if (fewer_teams) a.y += 10 * S + text(a + ImVec2(0, 10 * S), "Saves made with 32 teams need a season with 32 teams.", 13, C.error, Font::Regular, w).y;
    bottom = std::max(bottom, a.y);

    // A grabbed mod takes up and down for itself; left and right do nothing.
    if (!grabbed.empty()) {
        const auto it = std::find_if(mods.begin(), mods.end(), [&](const ModInfo& m) { return m.name == grabbed; });
        if (it == mods.end() || ImGui::IsMouseClicked(0)) { grabbed.clear(); save_order(); }
        else if (const ImGuiDir way = pressed_way(); way != ImGuiDir_None) {
            from = (int)(it - mods.begin());
            to = std::clamp(from + (way == ImGuiDir_Down) - (way == ImGuiDir_Up), 0, (int)mods.size() - 1);
            jump("h/" + grabbed);
        }
        at_column = -2;
        steered = true;
    }
    columns_end();
    if (from >= 0 && to != from) {
        const ModInfo m = mods[from];
        mods.erase(mods.begin() + from);
        mods.insert(mods.begin() + to, m);
    }
    if (gone >= 0 && free) { doomed = mods[gone].name; mods_error.clear(); show(View::RemoveMod, "no"); }

    ImGui::SetCursorScreenPos(ImVec2(at.x, bottom + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
    ImGui::PopID();
}
