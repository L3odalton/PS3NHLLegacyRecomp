// The page Rosters & mods, only there offline. Each folder of <install>\mods holds a mod, a
// roster or both (../installer.cpp, ../mod_import.cpp); here they are two lists that do not
// depend on each other: one roster is played, of the mods those that are on, the upper one
// first. The season belongs to the roster. A row's id is "r/" or "m/" and the folder's name.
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
    if (has("unpack") || has("zip") || has("extract")) return "This file could not be unpacked. Unpack it yourself and drop the folder on this window.";
    if (has("without a season")) return "The season of this roster could not be found.";
    if (has("unknown season")) return "This roster is of the season " + season_name(atoi(e.c_str() + e.rfind(' '))) + ", which the game does not know yet.";
    if (has("no game files")) return "This is not a roster or mod for NHL Legacy.";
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
    own_year = own_roster_season(at);
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    roster = ini.get("launcher", "roster");
    season_from = ini.get("launcher", "season_from", server.c_str());
    // One that is gone: the game takes the player's own (apply_roster).
    const bool there = roster == kServerRoster ? server_there : std::any_of(mods.begin(), mods.end(), [&](const ModInfo& m) { return m.roster && m.name == roster; });
    if (!there) roster.clear();
}

// The season of the roster that is played.
int App::roster_year() const
{
    if (roster == kServerRoster) return server_year;
    for (const ModInfo& m : mods) if (m.roster && m.name == roster) return m.season;
    return own_year;
}

void App::choose_roster(const std::string& r)
{
    if (r == roster) return;
    const bool had = roster_year() >= kFirst32;
    set_active_roster(dir.wstring(), roster = r);
    if (roster_year() >= kFirst32) fewer_teams = false;
    else if (had) fewer_teams = league_saves(dir);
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
    fresh.clear();
    added.clear();
    job = Job::Mods;
    work_error.clear();
    program_frac = 0;
    progress.cancel = false;
    worker = std::thread([this, what] {
        std::ofstream log(dir / "logs" / "mods.log", std::ios::app);
        for (const path& p : what) {
            std::string note;
            program_frac = 0;
            const std::string e = import_mod(dir.wstring(), p.wstring(), &program_frac, &progress.cancel, &note, &added);
            log << plat::utf8(p.filename()) << ": " << (e.empty() ? note : "ERROR: " + e) << "\n";
            if (!e.empty()) work_error = import_error(e);
        }
        work_done = true;
    });
}

// What was added is played from now on: the mods are on already, of the rosters the last one is chosen.
void App::mods_done()
{
    mods_error = work_error;
    read_mods();
    std::string chosen_roster;
    for (const std::string& n : added)
        for (const ModInfo& m : mods) {
            if (m.name != n) continue;
            if (m.roster) { chosen_roster = n; fresh.push_back("r/" + n); }
            if (m.game_files) fresh.push_back("m/" + n);
        }
    if (!chosen_roster.empty()) choose_roster(chosen_roster);
    if (!fresh.empty() && page == Page::Home && tab == Tab::Mods && view == View::Main && area != Area::Menu && area != Area::Bar)
        focus = chosen_roster.empty() ? fresh.back() : "r/" + chosen_roster;
}

// The mod and the roster of one folder go one by one, the folder with the last of them.
void App::remove_row()
{
    const bool is_roster = doomed[0] == 'r';
    const std::string n = doomed.substr(2);
    const auto m = std::find_if(mods.begin(), mods.end(), [&](const ModInfo& x) { return x.name == n; });
    if (m == mods.end()) return;
    path gone = dir / "mods" / plat::from_utf8(n);
    if (m->roster && m->game_files) gone /= is_roster ? "roster" : "USRDIR";
    if (!plat::recycle(gone)) { mods_error = is_roster ? "This roster could not be removed." : "This mod could not be removed."; return; }
    if (is_roster && roster == n) choose_roster(server_there ? kServerRoster : "");
    read_mods();
}

void App::draw_mods(ImVec2 o, ImVec2 size)
{
    static bool front = false;          // the folder may have changed while another window was in front
    const bool now_front = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS;
    if (now_front && !std::exchange(front, now_front)) mods_read = false;
    front = now_front;
    if (!mods_read && !busy()) read_mods();

    ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool removing = view == View::RemoveMod;
    const bool back = g.OpenPopupStack.empty() && !had_popup && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false));
    if (back && removing && (!ImGui::GetIO().NavVisible || (area != Area::Menu && area != Area::Bar))) {
        stepped_back = true;
        show(View::Main, doomed);
        jumping = true;
    }
    if (std::exchange(enter, false)) jump(removing ? "no" : "r/" + (roster));

    ImGui::SetCursorScreenPos(o);
    ImGui::PushID(removing);
    ImGui::BeginChild("mods", size, ImGuiChildFlags_NavFlattened);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float w = std::min(size.x - 80 * S, 760 * S), rh = 50 * S, pad = 16 * S, bh = 32 * S;
    ImVec2 p = at + ImVec2(0, 52 * S);
    removable = false;

    if (removing) {
        text(at, cut("Remove " + doomed.substr(2) + "?", 26, w), 26, C.text, Font::Bold);
        const float bw = button_width("Remove");
        if (button("yes", p, ImVec2(bw, bh), "Remove", Kind::Primary, !locked())) {
            remove_row();
            show(View::Main, "add");
            jumping = !ImGui::IsMouseReleased(0);
        }
        focus_on("yes");
        if (button("no", p + ImVec2(bw + 10 * S, 0), ImVec2(button_width("Cancel"), bh), "Cancel", Kind::Quiet)) show(View::Main, doomed);
        focus_on("no");
        ImGui::EndChild();
        ImGui::PopID();
        return;
    }

    const bool free = !locked();
    if (ImGui::IsMouseClicked(0) || pressed_way() != ImGuiDir_None) fresh.clear();
    auto line = [&](ImVec2 a) { dl->AddLine(a + ImVec2(pad, 0), a + ImVec2(w - pad, 0), C.line, S); };
    auto two_lines = [&](ImVec2 a, const std::string& name, const std::string& more, float width) {
        text(a + ImVec2(0, 6 * S), cut(name, 14, width), 14, C.text);
        text(a + ImVec2(0, 27 * S), cut(more, 12, width), 12, C.dim);
    };
    auto fill = [&](ImVec2 a, ImU32 c) { dl->AddRectFilled(a + ImVec2(6 * S, 4 * S), a + ImVec2(w - 6 * S, rh - 4 * S), c, 4 * S); };
    auto lit = [&](ImVec2 a, const std::string& id) {
        if (std::find(fresh.begin(), fresh.end(), id) != fresh.end()) fill(a, (C.accent & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 45));
    };

    // X when it is let go: while it is down the library takes the selection away.
    static std::string aimed;
    const bool x_down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceLeft), x_up = ImGui::IsKeyReleased(ImGuiKey_GamepadFaceLeft);
    const std::string aim = x_up ? aimed : "";
    if (!x_down) aimed.clear();
    // After a row's item: the three dots at its end and what they open. Returns the entry that
    // was picked, else -1. The dots are for the mouse; X, the menu key and Delete do the same.
    auto dots = [&](ImVec2 a, const std::string& id, const std::vector<const char*>& names) {
        const std::string pop = "more/" + id;
        if (ImGui::IsItemFocused()) {
            removable = true;
            if (!x_down) aimed = id;
            if (free && (ImGui::IsKeyPressed(ImGuiKey_Menu, false) || ImGui::IsKeyPressed(ImGuiKey_Delete, false))) ImGui::OpenPopup(pop.c_str());
        }
        if (free && aim == id) ImGui::OpenPopup(pop.c_str());
        const ImVec2 c = a + ImVec2(w - pad - 12 * S, rh / 2), h(16 * S, 16 * S);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::SetCursorScreenPos(c - h);
        if (ImGui::InvisibleButton(("dots/" + id).c_str(), h * 2)) ImGui::OpenPopup(pop.c_str());
        ImGui::PopItemFlag();
        if (ImGui::IsItemHovered() || ImGui::IsPopupOpen(pop.c_str())) dl->AddRectFilled(c - h, c + h, C.hover, 4 * S);
        for (int k = -1; k <= 1; k++) dl->AddCircleFilled(c + ImVec2(k * 5 * S, 0), 1.6f * S, C.text);

        const float in = 4 * S, eh = 34 * S, bw = 150 * S, all = names.size() * eh + 2 * in, end = o.y + size.y;
        const float below = c.y + h.y + 2 * S;
        ImGui::SetNextWindowPos(ImVec2(c.x + h.x - bw, below + all <= end ? below : c.y - h.y - 2 * S - all));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C.panel);
        ImGui::PushStyleColor(ImGuiCol_Border, C.edge);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 6 * S);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S);
        int picked = -1;
        if (ImGui::BeginPopup(pop.c_str())) {
            const ImVec2 q = ImGui::GetCursorScreenPos(), row(bw - 2 * in, eh);
            ImGui::Dummy(ImVec2(bw, all));
            for (int k = 0; k < (int)names.size(); k++) {
                const ImVec2 e = q + ImVec2(in, in + k * eh);
                ImGui::SetCursorScreenPos(e);
                if (ImGui::InvisibleButton(names[k], row, ImGuiButtonFlags_EnableNav)) picked = k;
                if (!k) ImGui::SetItemDefaultFocus();
                if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(e, e + row, C.hover, 4 * S);
                text(e + ImVec2(10 * S, (eh - measure(names[k], 14).y) / 2), names[k], 14, C.text);
            }
            if (picked >= 0) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        return picked;
    };
    std::string remove;

    text(at, "Rosters & mods", 26, C.text, Font::Bold);
    columns_begin();
    const float aw = button_width("Add");
    if (button("add", at + ImVec2(w - aw, 0), ImVec2(aw, bh), "Add", Kind::Primary, free)) choose(Pick::Mod);
    place("add", -1);
    if (busy() && job == Job::Mods) {
        const std::string t = program_frac > 0 ? "Adding, " + std::to_string((int)(program_frac * 100)) + "%" : "Adding";
        text(at + ImVec2(w - aw - 16 * S - measure(t, 14).x, (bh - measure(t, 14).y) / 2), t, 14, C.dim);
    }
    if (!mods_error.empty()) p.y += text(p, mods_error, 14, C.error, Font::Regular, w).y + 14 * S;
    ImGui::BeginDisabled(!free);

    // ---- the roster
    text(p, "Roster", 14, C.text, Font::Bold);
    struct Choice { std::string id, name, more; bool added; };
    std::vector<Choice> all;
    if (server_there) all.push_back({ kServerRoster, server_year ? "NHL " + season_name(server_year) : "Server roster", "From " + season_from, false });
    for (const ModInfo& m : mods) if (m.roster) all.push_back({ m.name, m.name, m.season ? season_name(m.season) : "", true });
    all.push_back({ "", "NHL " + season_name(own_year), own_year == 2015 ? "Original game" : "Saved in the game", false });
    ImVec2 a = p + ImVec2(0, 28 * S);
    panel(a, a + ImVec2(w, all.size() * rh));
    std::string take = roster;
    for (size_t i = 0; i < all.size(); i++, a.y += rh) {
        const std::string id = "r/" + all[i].id;
        const ImVec2 in(6 * S, 4 * S), dot = a + ImVec2(pad + 9 * S, rh / 2);
        const bool now = all[i].id == roster;
        if (i) line(a);
        lit(a, id);
        ImGui::SetCursorScreenPos(a + in);
        ImGui::SetNextItemAllowOverlap();
        if (ImGui::InvisibleButton(id.c_str(), ImVec2(w, rh) - in * 2, ImGuiButtonFlags_EnableNav)) take = all[i].id;
        place(id.c_str(), 0);
        const bool over = ImGui::IsItemHovered();
        if (over) fill(a, C.hover);
        dl->AddCircle(dot, 8.5f * S, now ? C.accent : C.dim, 0, now ? 1.5f * S : S);
        if (now) dl->AddCircleFilled(dot, 4.5f * S, C.accent);
        two_lines(a + ImVec2(pad + 30 * S, 0), all[i].name, all[i].more, w - 2 * pad - 70 * S);
        if (all[i].added && dots(a, id, { "Remove" }) == 0) remove = id;
    }
    if (take != roster) choose_roster(take);
    if (fewer_teams) a.y += 10 * S + text(a + ImVec2(0, 10 * S), "Saves made with 32 teams need a roster of 2021-22 or later.", 13, C.error, Font::Regular, w).y;

    // ---- the mods; the upper one wins
    p = a + ImVec2(0, 22 * S);
    text(p, "Mods", 14, C.text, Font::Bold);
    a = p + ImVec2(0, 28 * S);
    std::vector<int> shown;
    for (int i = 0; i < (int)mods.size(); i++) if (mods[i].game_files) shown.push_back(i);
    int from = -1, to = -1;
    if (shown.empty()) {
        const ImVec2 b(w, 112 * S);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("drop", b) && free) choose(Pick::Mod);
        ImGui::PopItemFlag();
        const ImU32 c = ImGui::IsItemHovered() ? C.text : C.dim;
        const float dash = 5 * S, r = 6 * S;
        for (float x = r; x < b.x - r; x += 2 * dash)
            for (float y : { 0.f, b.y }) dl->AddLine(a + ImVec2(x, y), a + ImVec2(std::min(x + dash, b.x - r), y), c, S);
        for (float y = r; y < b.y - r; y += 2 * dash)
            for (float x : { 0.f, b.x }) dl->AddLine(a + ImVec2(x, y), a + ImVec2(x, std::min(y + dash, b.y - r)), c, S);
        text(a + (b - measure("Drop files here", 14)) / 2, "Drop files here", 14, c);
        a.y += b.y;
    } else panel(a, a + ImVec2(w, shown.size() * rh));
    for (size_t k = 0; k < shown.size(); k++, a.y += rh) {
        ModInfo& m = mods[shown[k]];
        const std::string id = "m/" + m.name;
        if (k) line(a);
        lit(a, id);
        two_lines(a + ImVec2(pad, 0), m.name, files_text(m.game_files), w - 2 * pad - 100 * S);
        if (toggle(id.c_str(), a + ImVec2(pad, 4 * S), ImVec2(w - 2 * pad - 44 * S, rh - 8 * S), &m.enabled)) set_mod_enabled(dir.wstring(), m.name, m.enabled);
        place(id.c_str(), 0);
        std::vector<const char*> can;
        if (k) can.push_back("Move up");
        if (k + 1 < shown.size()) can.push_back("Move down");
        can.push_back("Remove");
        const int n = dots(a, id, can);
        if (n < 0) continue;
        const std::string what = can[n];
        if (what == "Remove") remove = id;
        else { from = shown[k]; to = shown[what == "Move up" ? k - 1 : k + 1]; }
    }
    ImGui::EndDisabled();
    columns_end();
    if (from >= 0) {
        jump("m/" + mods[from].name);
        std::swap(mods[from], mods[to]);
        save_order();
    }
    if (!remove.empty() && free) { doomed = remove; mods_error.clear(); show(View::RemoveMod, "no"); }

    ImGui::SetCursorScreenPos(ImVec2(at.x, a.y + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
    ImGui::PopID();

    if (drag.x < 0 || !free) return;
    ImGui::SetCursorScreenPos(o);       // a window of its own, over the page's
    ImGui::BeginChild("over", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoInputs);
    const ImVec2 in(18 * S, 18 * S);
    dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(o, o + size, (C.bg & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 225));
    dl->AddRect(o + in, o + size - in, C.accent, 12 * S, 0, 2 * S);
    text(o + (size - measure("Drop to add", 20, Font::Bold)) / 2, "Drop to add", 20, C.text, Font::Bold);
    ImGui::EndChild();
}
