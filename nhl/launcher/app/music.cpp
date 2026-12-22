// The page Music. EA Trax: the player's songs in the game's menus (<install>\music\EA Trax,
// built into the game at Play by ../trax.cpp). Custom Audio: every other folder in music\ is a
// playlist that the game's own Custom Audio screen offers. Import and Export: one file with
// playlists and the choices made in that screen (../audio_pack.cpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <utility>

#include "../ini.h"
#include "../trax.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"
#include "plat.h"

using namespace look;
namespace fs = std::filesystem;

namespace {
constexpr const char* kTrax = "EA Trax";
const std::vector<const char*> kVolumes = { "Low", "Medium", "High", "Max" };
constexpr const char* kGains[] = { "0", "6", "12", "18" };      // dB

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
std::string songs_text(int n) { return std::to_string(n) + (n == 1 ? " song" : " songs"); }
std::string size_text(uint64_t bytes) { return std::to_string((bytes + (1 << 20) - 1) >> 20) + " MB"; }

// The start of s and "...", as wide as there is room.
std::string cut(const std::string& s, float size, float width)
{
    if (measure(s, size).x <= width) return s;
    size_t n = s.size();
    while (n) {
        do n--; while (n && ((unsigned char)s[n] & 0xC0) == 0x80);
        if (measure(s.substr(0, n) + "...", size).x <= width) break;
    }
    return s.substr(0, n) + "...";
}

std::vector<fs::path> songs_in(const fs::path& folder, bool trax)
{
    std::vector<fs::path> out;
    std::error_code ec, e2;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(e2) && is_song_file(it->path().wstring(), trax)) out.push_back(it->path());
    std::sort(out.begin(), out.end(), [](const fs::path& a, const fs::path& b) { return lower(plat::utf8(a)) < lower(plat::utf8(b)); });
    return out;
}

// What a folder of this name would be called, "" when it cannot be one.
std::string folder_name(std::string s)
{
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return c < 32 || strchr("<>:\"/\\|?*", c); }), s.end());
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    while (!s.empty() && (s[0] == ' ' || s[0] == '.')) s.erase(0, 1);
    const std::string stem = lower(s.substr(0, s.find('.')));
    for (const char* no : { "con", "prn", "aux", "nul" }) if (stem == no) return "";
    if (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && stem[3] >= '0' && stem[3] <= '9') return "";
    return s;
}
}  // namespace

App::path App::trax_dir() const { return dir / "music" / kTrax; }

void App::read_songs(const path& folder, bool trax, std::vector<Song>& out)
{
    out.clear();
    std::error_code ec;
    for (const path& p : songs_in(folder, trax)) out.push_back({ p, std::to_string(fs::file_size(p, ec)) + "|" + plat::utf8(p) });
}

void App::read_music()
{
    music_read = ImGui::GetTime();
    read_songs(trax_dir(), true, trax);
    lists.clear();
    std::error_code ec, e2;
    const path music = dir / "music";
    for (fs::directory_iterator it(music, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = plat::utf8(it->path().filename());
        if (it->is_directory(e2) && n[0] != '.' && lower(n) != lower(kTrax)) lists.push_back({ it->path(), n, (int)songs_in(it->path(), false).size() });
    }
    std::sort(lists.begin(), lists.end(), [](const Playlist& a, const Playlist& b) { return lower(a.name) < lower(b.name); });
    // Songs that are in no playlist: the game has them in its list of all music only.
    if (const int n = (int)songs_in(music, false).size()) lists.push_back({ music, "Other songs", n });
    if (view == View::List) {
        if (fs::is_directory(list.folder, ec)) read_songs(list.folder, false, songs);
        else show(View::Main);
    }
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    const int g = atoi(ini.get("game", "usermusic_gain", kGains[2]).c_str());
    volume = g >= 18 ? 3 : g >= 12 ? 2 : g >= 6 ? 1 : 0;
}

void App::show(View v, const std::string& first)
{
    view = v;
    focus = first;
    keys = false;
    music_read = -1;
}

bool App::music_locked() const { return busy() || want_play || connecting || to_update; }

// ---- the work ------------------------------------------------------------------

void App::add_songs(const std::vector<std::pair<path, std::vector<path>>>& what)
{
    if (music_locked()) return;
    music_error.clear();
    std::vector<std::pair<path, path>> files;       // from, folder
    for (const auto& [folder, from] : what)
        for (const path& p : from) if (is_song_file(p.wstring(), folder == trax_dir())) files.push_back({ p, folder });
    if (files.empty()) { music_error = "The game cannot play these files."; return; }
    job = Job::Songs;
    work_error.clear();
    worker = std::thread([this, files] {
        for (const auto& [from, folder] : files) {
            std::error_code ec;
            fs::create_directories(folder, ec);
            path to = folder / from.filename();
            bool there = false;
            for (int n = 2; fs::exists(to, ec); n++) {      // another song of this name keeps its place
                if (fs::file_size(to, ec) == fs::file_size(from, ec)) { there = true; break; }
                to = folder / from.stem();
                to += plat::from_utf8(" (" + std::to_string(n) + ")");
                to += from.extension();
            }
            if (there) continue;
            ec.clear();
            if (!fs::copy_file(from, to, ec) || ec) {
                fs::remove(to, ec);
                work_error = "Not all songs could be copied. Is the drive full?";
                break;
            }
        }
        work_done = true;
    });
}

void App::pick_pack(const path& p)
{
    if (music_locked()) return;
    music_error.clear();
    if (!is_audio_pack(p.wstring())) { music_error = "This is not an exported music file."; return; }
    pack = p;
    // The file's Custom Audio choices would replace the player's own.
    if (audio_pack_has_choices(p.wstring()) && scan_audio_pack(dir.wstring()).slots) show(View::Import, "replace");
    else import_pack(true);
}

void App::import_pack(bool choices)
{
    if (music_locked()) return;
    show(View::Main, "import");
    job = Job::Import;
    work_error.clear();
    worker = std::thread([this, choices] {
        std::string note;
        const std::string e = import_audio_pack(dir.wstring(), pack.wstring(), &note, choices);
        std::ofstream(dir / "logs" / "music.log", std::ios::app) << (e.empty() ? note : "import: " + e) << "\n";
        if (!e.empty()) work_error = "The import failed. Is the drive full?";
        work_done = true;
    });
}

void App::export_pack()
{
    if (music_locked()) return;
    std::vector<std::wstring> folders;
    for (size_t i = 0; i < scan.items.size(); i++) if (chosen[i]) folders.push_back(scan.items[i].folder);
    show(View::Main, "export");
    job = Job::Export;
    work_error.clear();
    worker = std::thread([this, folders] {
        std::wstring file;
        std::string note;
        const std::string e = export_audio_pack(dir.wstring(), folders, with_choices, &file, &note);
        std::ofstream(dir / "logs" / "music.log", std::ios::app) << (e.empty() ? note : "export: " + e) << "\n";
        if (!e.empty()) work_error = "The file could not be saved. Is the drive full?";
        report_file = file;
        work_done = true;
    });
}

void App::music_done()
{
    music_error = work_error;
    music_read = -1;
    if (job == Job::Export && work_error.empty()) plat::reveal(report_file);
}

void App::remove_song(const path& p)
{
    if (music_locked()) return;
    music_error = plat::recycle(p) ? "" : "This song could not be removed.";
    music_read = -1;
}

void App::name_list()
{
    const std::string n = folder_name(typed);
    std::error_code ec;
    if (n.empty()) { music_error = "This name cannot be used."; return; }
    const path to = dir / "music" / plat::from_utf8(n);
    const bool same = !naming_new && lower(n) == lower(list.name);      // only capitals change
    if (lower(n) == lower(kTrax) || (!same && fs::exists(to, ec))) { music_error = "This name is already used."; return; }
    if (naming_new) fs::create_directories(to, ec);
    const std::string e = ec ? ec.message() : naming_new ? "" : rename_playlist(dir.wstring(), list.folder.filename().wstring(), to.filename().wstring());
    if (!e.empty()) {
        std::ofstream(dir / "logs" / "music.log", std::ios::app) << "name: " << e << "\n";
        music_error = "The name could not be saved.";
        return;
    }
    music_error.clear();
    list = { to, n, 0 };
    show(View::List, naming_new ? "add" : "rename");
}

// ---- files dropped on the window -------------------------------------------------

// The folder they go to when they are let go at p; empty: none.
App::path App::drop_target(ImVec2 p) const
{
    if (page != Page::Home || tab != Tab::Music) return {};
    if (view == View::List) return list.folder;
    if (view != View::Main) return {};
    for (const auto& [box, folder] : drop_rows) if (p.x >= box.x && p.x < box.z && p.y >= box.y && p.y < box.w) return folder;
    return trax_dir();
}

void App::dropped(const std::vector<path>& what)
{
    const ImVec2 p = std::exchange(drag, ImVec2(-1, -1));
    if (page == Page::Setup) { for (const path& f : what) drop(f); return; }
    const path to = drop_target(p);
    if (to.empty() || what.empty()) return;
    std::vector<std::pair<path, std::vector<path>>> all = { { to, {} } };
    for (const path& f : what) {
        std::error_code ec;
        if (fs::is_directory(f, ec)) {
            const std::string n = folder_name(plat::utf8(f.filename()));
            std::vector<path> in = songs_in(f, false);
            if (view == View::Main && !n.empty() && lower(n) != lower(kTrax)) all.push_back({ dir / "music" / plat::from_utf8(n), in });
            else all[0].second.insert(all[0].second.end(), in.begin(), in.end());
        } else if (is_audio_pack(f.wstring())) { pick_pack(f); return; }
        else all[0].second.push_back(f);
    }
    add_songs(all);
}

// ---- drawing ---------------------------------------------------------------------

void App::draw_music(ImVec2 o, ImVec2 size)
{
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (music_read < 0 || ImGui::GetTime() - music_read > 2) read_music();      // the folders may change outside, too
    // B and Escape lead from a view back to the page, and from there to the menu.
    if (view != View::Main && area != Area::Menu && area != Area::Bar && !had_popup && g.OpenPopupStack.empty()
        && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        stepped_back = true;
        if (keys) { keys = false; jump("field"); }
        else leave_view();
    }
    if (std::exchange(enter, false))
        jump(view == View::Name ? "field" : view == View::Delete ? "no" : view == View::Export ? "x0" : view == View::Import ? "replace" : "add");
    if (stepped_back && !focus.empty()) jumping = true;

    const View now = view;          // a button may change it: that counts from the next frame
    ImGui::SetCursorScreenPos(o);
    ImGui::PushID((int)now);
    ImGui::BeginChild("music", size, ImGuiChildFlags_NavFlattened);
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float room = size.x - 80 * S, gap = 16 * S, rh = 50 * S, pad = 16 * S, bh = 32 * S;
    const bool two = room >= 600 * S;
    const float w = std::min(two ? std::floor((room - gap) / 2) : room, 520 * S), wide = two ? 2 * w + gap : w;
    float bottom = at.y;
    const path target = drag.x >= 0 ? drop_target(drag) : path();
    drop_rows.clear();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto marked = [&](ImVec2 a, ImVec2 b) { dl->AddRect(a, b, C.accent, 12 * S, 0, 2 * S); };

    // Buttons in a line that ends at right; id, label, action.
    struct B { const char* id; const char* label; std::function<void()> act; };
    auto buttons = [&](ImVec2 right, const std::vector<B>& bs, int column) {
        float x = right.x;
        for (const B& b : bs) x -= button_width(b.label) + 10 * S;
        for (const B& b : bs) {
            const float bw = button_width(b.label);
            const bool hit = button(b.id, ImVec2(x + 10 * S, right.y), ImVec2(bw, bh), b.label, Kind::Quiet);
            if (now == View::Main) place(b.id, column); else focus_on(b.id);
            if (hit) b.act();
            x += bw + 10 * S;
        }
    };
    auto line = [&](ImVec2 p, float width, bool first) { if (!first) dl->AddLine(p + ImVec2(pad, 0), p + ImVec2(width - pad, 0), C.line, S); };
    auto label = [&](ImVec2 p, const std::string& s, float size, ImU32 col) { text(p + ImVec2(pad, (rh - measure(s, size).y) / 2), s, size, col); };
    auto row_button = [&](const char* id, ImVec2 p, float width) {
        const ImVec2 in(6 * S, 4 * S);
        ImGui::SetCursorScreenPos(p + in);
        const bool hit = ImGui::InvisibleButton(id, ImVec2(width, rh) - in * 2, ImGuiButtonFlags_EnableNav);
        return hit;
    };
    // The songs of a folder in a box; returns its height.
    auto song_rows = [&](ImVec2 p, float width, std::vector<Song>& all, const char* prefix) {
        const float h = std::max<size_t>(1, all.size()) * rh;
        panel(p, p + ImVec2(width, h));
        if (all.empty()) label(p, "No songs", 14, C.dim);
        int gone = -1;
        for (int i = 0; i < (int)all.size(); i++) {
            Song& s = all[i];
            const ImVec2 a = p + ImVec2(0, i * rh), x = a + ImVec2(width - pad - 8 * S, rh / 2);
            const std::string id = prefix + std::to_string(i);
            line(a, width, !i);
            const bool hit = row_button(id.c_str(), a, width), seen = ImGui::IsItemVisible();
            const bool over = ImGui::IsItemHovered() && ImGui::GetIO().MousePos.x > x.x - 18 * S;
            if (now == View::Main) place(id.c_str(), 0); else focus_on(id.c_str());
            if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) gone = i;
            if (hit && ImGui::IsMouseReleased(0)) { if (over) gone = i; }
            else if (hit) ImGui::OpenPopup(id.c_str());
            if (!seen) continue;
            auto known = details.find(s.key);
            if (known == details.end()) {
                if (SDL_GetTicks() - frame_start < 12) {
                    TraxSong t;
                    song_details(s.file.wstring(), t.artist, t.title);
                    known = details.emplace(s.key, std::pair{ t.title, t.artist }).first;
                } else reading = true;
            }
            const std::string title = known != details.end() ? known->second.first : plat::utf8(s.file.stem()), artist = known != details.end() ? known->second.second : "";
            const float tw = width - 2 * pad - 30 * S;
            if (artist.empty()) label(a, cut(title, 14, tw), 14, C.text);
            else {
                text(a + ImVec2(pad, 6 * S), cut(title, 14, tw), 14, C.text);
                text(a + ImVec2(pad, 27 * S), cut(artist, 12, tw), 12, C.dim);
            }
            if (over) dl->AddRectFilled(x - ImVec2(14 * S, 14 * S), x + ImVec2(14 * S, 14 * S), C.hover, 4 * S);
            dl->AddLine(x - ImVec2(4 * S, 4 * S), x + ImVec2(4 * S, 4 * S), C.dim, 1.2f * S);
            dl->AddLine(x + ImVec2(-4 * S, 4 * S), x + ImVec2(4 * S, -4 * S), C.dim, 1.2f * S);

            // A and Enter on a song: what can be done with it.
            const ImVec2 box(116 * S, 38 * S);
            ImGui::SetNextWindowPos(a + ImVec2(width - pad - box.x, rh - 6 * S));
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C.panel);
            ImGui::PushStyleColor(ImGuiCol_Border, C.edge);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 6 * S);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S);
            if (ImGui::BeginPopup(id.c_str())) {
                const ImVec2 c = ImGui::GetCursorScreenPos(), in(4 * S, 4 * S);
                ImGui::Dummy(box);
                ImGui::SetCursorScreenPos(c + in);
                if (ImGui::InvisibleButton("remove", box - in * 2, ImGuiButtonFlags_EnableNav)) { gone = i; ImGui::CloseCurrentPopup(); }
                ImGui::SetItemDefaultFocus();
                if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(c + in, c + box - in, C.hover, 4 * S);
                text(c + ImVec2(14 * S, (box.y - measure("Remove", 14).y) / 2), "Remove", 14, C.text);
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }
        if (gone >= 0 && !music_locked()) {
            const bool with_keys = !ImGui::IsMouseReleased(0);
            remove_song(all[gone].file);
            focus = all.size() < 2 ? "add" : prefix + std::to_string(std::min(gone, (int)all.size() - 2));
            jumping = with_keys;
        }
        return h;
    };

    // The title, a view's way back in front of it, and what is going on.
    const bool sub = now != View::Main;
    const std::string title = now == View::List ? list.name : now == View::Name ? naming_new ? "New playlist" : "Rename" : now == View::Export ? "Export"
                            : now == View::Delete ? "Delete " + list.name + "?" : now == View::Import ? "Replace your Custom Audio choices?" : "Music";
    ImVec2 t = at;
    if (now == View::List || now == View::Export) {
        ImGui::SetCursorScreenPos(at + ImVec2(-6 * S, 0));
        if (ImGui::InvisibleButton("up", ImVec2(28 * S, bh), ImGuiButtonFlags_EnableNav)) leave_view();
        if (ImGui::IsItemHovered()) dl->AddRectFilled(at + ImVec2(-6 * S, 0), at + ImVec2(22 * S, bh), C.hover, 4 * S);
        const ImVec2 c = at + ImVec2(8 * S, bh / 2), v[] = { c + ImVec2(3 * S, -5.5f * S), c + ImVec2(-2.5f * S, 0), c + ImVec2(3 * S, 5.5f * S) };
        dl->AddPolyline(v, 3, C.dim, 0, 1.6f * S);
        t.x += 30 * S;
    }
    const bool loose = now == View::List && list.folder == dir / "music";
    std::vector<B> top;
    if (!sub) {
        top = { { "import", "Import", [&] { if (!music_locked()) choose(Pick::Pack); } } };
        if (!trax.empty() || !lists.empty())
            top.push_back({ "export", "Export", [&] {
                scan = scan_audio_pack(dir.wstring());
                scan.items.erase(std::remove_if(scan.items.begin(), scan.items.end(), [](const AudioPackItem& i) { return !i.songs; }), scan.items.end());
                if (scan.items.empty()) return;
                chosen.clear();
                for (const AudioPackItem& i : scan.items) chosen.push_back(lower(i.label) != lower(kTrax));
                if (scan.items.size() == 1) chosen[0] = 1;
                with_choices = true;
                music_error.clear();
                show(View::Export, "x0");
            } });
    } else if (now == View::List) {
        top = { { "add", "Add songs", [&] { if (!music_locked()) { add_to = list.folder; choose(Pick::Songs); } } } };
        if (!loose) {
            top.push_back({ "rename", "Rename", [&] { if (!music_locked()) { naming_new = false; typed = list.name; music_error.clear(); show(View::Name, "field"); } } });
            top.push_back({ "delete", "Delete", [&] { if (!music_locked()) { music_error.clear(); show(View::Delete, "no"); } } });
        }
    }
    float used = 0;
    for (const B& b : top) used += button_width(b.label) + 10 * S;
    const bool ours = busy() && (job == Job::Songs || job == Job::Import || job == Job::Export);
    const std::string doing = !ours ? "" : job == Job::Songs ? "Adding songs" : job == Job::Import ? "Importing" : "Saving";
    text(t, cut(title, 26, wide - used - (t.x - at.x) - 40 * S), 26, C.text, Font::Bold);
    if (!doing.empty()) text(ImVec2(at.x + wide - used - 8 * S - measure(doing, 14).x, at.y + (bh - measure(doing, 14).y) / 2), doing, 14, C.dim);

    columns_begin();
    if (now != View::Main) columns_free();
    buttons(ImVec2(at.x + wide, at.y), top, -1);
    ImVec2 p = at + ImVec2(0, 52 * S);
    if (!music_error.empty() && now != View::Name) p.y += text(p, music_error, 14, C.error, Font::Regular, wide).y + 14 * S;

    switch (now) {
    case View::Main: {
        auto head = [&](ImVec2 a, const char* s, const B& b, int column) {
            text(a + ImVec2(0, (bh - measure(s, 14, Font::Bold).y) / 2), s, 14, C.text, Font::Bold);
            buttons(ImVec2(a.x + w, a.y), { b }, column);
        };
        head(p, kTrax, { "add", "Add songs", [&] { if (!music_locked()) { add_to = trax_dir(); choose(Pick::Songs); } } }, 0);
        ImVec2 q = p + ImVec2(0, bh + 10 * S);
        float h = song_rows(q, w, trax, "trax");
        if (target == trax_dir()) marked(q, q + ImVec2(w, h));
        if (trax.size() > (size_t)kTraxMax) h += 10 * S + text(q + ImVec2(0, h + 10 * S), "The game plays only the first " + std::to_string(kTraxMax) + ".", 13, C.error, Font::Regular, w).y;
        bottom = q.y + h;

        const int col = two ? 1 : 0;
        p = two ? p + ImVec2(w + gap, 0) : ImVec2(p.x, bottom + 24 * S);
        head(p, "Custom Audio", { "new", "New playlist", [&] { if (!music_locked()) { naming_new = true; typed.clear(); music_error.clear(); show(View::Name, "field"); } } }, col);
        q = p + ImVec2(0, bh + 10 * S);
        const float rows = (float)std::max<size_t>(1, lists.size());
        panel(q, q + ImVec2(w, (rows + 1) * rh));
        if (lists.empty()) label(q, "No playlists", 14, C.dim);
        const Playlist* open = nullptr;
        for (size_t i = 0; i < lists.size(); i++) {
            const ImVec2 a = q + ImVec2(0, i * rh), c = a + ImVec2(w - pad - 4 * S, rh / 2);
            const std::string id = "list" + std::to_string(i), n = songs_text(lists[i].songs);
            line(a, w, !i);
            if (row_button(id.c_str(), a, w)) open = &lists[i];
            if (ImGui::IsItemHovered()) dl->AddRectFilled(a + ImVec2(6 * S, 4 * S), a + ImVec2(w - 6 * S, rh - 4 * S), C.hover, 4 * S);
            place(id.c_str(), col);
            const float nw = measure(n, 14).x;
            label(a, cut(lists[i].name, 14, w - 2 * pad - nw - 40 * S), 14, C.text);
            text(ImVec2(c.x - 14 * S - nw, a.y + (rh - measure(n, 14).y) / 2), n, 14, C.dim);
            const ImVec2 v[] = { c + ImVec2(-2 * S, -4 * S), c + ImVec2(2 * S, 0), c + ImVec2(-2 * S, 4 * S) };
            dl->AddPolyline(v, 3, C.dim, 0, 1.3f * S);
            drop_rows.push_back({ ImVec4(a.x, a.y, a.x + w, a.y + rh), lists[i].folder });
            if (target == lists[i].folder) marked(a, a + ImVec2(w, rh));
        }
        const ImVec2 a = q + ImVec2(0, rows * rh), box(116 * S, 32 * S);
        line(a, w, false);
        label(a, "Volume", 14, C.text);
        if (const int n = dropdown("volume", a + ImVec2(w - pad - box.x, (rh - box.y) / 2), box, kVolumes[volume], kVolumes, volume); n >= 0)
            save("game", "usermusic_gain", kGains[volume = n]);
        place("volume", col);
        bottom = std::max(bottom, a.y + rh);
        if (open) { list = *open; at_list = "list" + std::to_string(open - lists.data()); music_error.clear(); show(View::List, "add"); }
        break;
    }
    case View::List: {
        const float h = song_rows(p, wide, songs, "song");
        if (!target.empty()) marked(p, p + ImVec2(wide, h));
        bottom = p.y + h;
        break;
    }
    case View::Name: {
        const float in = std::min(wide, 420 * S);
        if (field("field", p, ImVec2(in, 44 * S), &typed, "Goal songs", pad_used, false, true)) {
            if (pad_used) { keys = true; jump("k0"); }
            else name_list();
        }
        if (focus == "field" && !pad_used) { focus.clear(); jumping = false; ImGui::SetKeyboardFocusHere(-1); }
        focus_on("field");
        p.y += 54 * S;
        if (!music_error.empty()) p.y += text(p, music_error, 14, C.error, Font::Regular, in).y + 12 * S;
        if (keys && pad_used) p.y += draw_keys(p, in);
        const char* ok = naming_new ? "Create" : "Save";
        const float bw = button_width(ok);
        if (view == View::Name && button("ok", p, ImVec2(bw, bh), ok, Kind::Primary, !typed.empty())) name_list();
        focus_on("ok");
        if (button("cancel", p + ImVec2(bw + 10 * S, 0), ImVec2(button_width("Cancel"), bh), "Cancel", Kind::Quiet)) leave_view();
        focus_on("cancel");
        bottom = p.y + bh;
        break;
    }
    case View::Delete: {
        text(p, songs_text((int)songs.size()), 14, C.dim);
        p.y += 36 * S;
        const float bw = button_width("Delete");
        if (button("yes", p, ImVec2(bw, bh), "Delete", Kind::Primary) && !music_locked()) {
            const bool gone = plat::recycle(list.folder);
            show(View::Main, "new");
            music_error = gone ? "" : "This playlist could not be deleted.";
        }
        focus_on("yes");
        if (button("no", p + ImVec2(bw + 10 * S, 0), ImVec2(button_width("Cancel"), bh), "Cancel", Kind::Quiet)) leave_view();
        focus_on("no");
        break;
    }
    case View::Export: {
        int slots = 0, n = 0, all = 0;
        uint64_t bytes = 0;
        for (size_t i = 0; i < scan.items.size(); i++) {
            all += scan.items[i].slots;
            if (chosen[i]) { slots += scan.items[i].slots; n += scan.items[i].songs; bytes += scan.items[i].bytes; }
        }
        const size_t rows = scan.items.size() + (all > 0);
        panel(p, p + ImVec2(wide, rows * rh));
        auto tick_row = [&](const std::string& id, size_t i, const std::string& name, const std::string& value, bool on) {
            const ImVec2 a = p + ImVec2(0, i * rh), b = a + ImVec2(pad, (rh - 18 * S) / 2);
            line(a, wide, !i);
            const bool hit = row_button(id.c_str(), a, wide);
            const bool over = ImGui::IsItemHovered();
            focus_on(id.c_str());
            if (on) { dl->AddRectFilled(b, b + ImVec2(18 * S, 18 * S), over ? C.fill_hover : C.fill, 4 * S); tick(b + ImVec2(3 * S, 3 * S), 12 * S, IM_COL32_WHITE); }
            else { if (over) dl->AddRectFilled(b, b + ImVec2(18 * S, 18 * S), C.hover, 4 * S); dl->AddRect(b, b + ImVec2(18 * S, 18 * S), C.edge, 4 * S); }
            const float vw = measure(value, 14).x;
            label(a + ImVec2(28 * S, 0), cut(name, 14, wide - 2 * pad - vw - 50 * S), 14, C.text);
            text(ImVec2(a.x + wide - pad - vw, a.y + (rh - measure(value, 14).y) / 2), value, 14, C.dim);
            return hit;
        };
        for (size_t i = 0; i < scan.items.size(); i++) {
            const AudioPackItem& it = scan.items[i];
            if (tick_row("x" + std::to_string(i), i, it.folder.empty() ? "Other songs" : it.label, songs_text(it.songs) + ", " + size_text(it.bytes), chosen[i])) chosen[i] = !chosen[i];
        }
        if (all && tick_row("x" + std::to_string(scan.items.size()), scan.items.size(), "Custom Audio choices", std::to_string(slots), with_choices)) with_choices = !with_choices;
        p.y += rows * rh + 20 * S;
        const float bw = button_width("Save");
        const bool go_on = button("save", p, ImVec2(bw, bh), "Save", Kind::Primary, n > 0);
        focus_on("save");
        if (button("cancel", p + ImVec2(bw + 10 * S, 0), ImVec2(button_width("Cancel"), bh), "Cancel", Kind::Quiet)) leave_view();
        focus_on("cancel");
        const std::string sum = songs_text(n) + ", " + size_text(bytes);
        text(p + ImVec2(bw + button_width("Cancel") + 28 * S, (bh - measure(sum, 14).y) / 2), sum, 14, C.dim);
        bottom = p.y + bh;
        if (go_on) export_pack();
        break;
    }
    case View::Import: {
        text(p, cut(plat::utf8(pack.filename()), 14, wide), 14, C.dim);
        p.y += 36 * S;
        float x = p.x;
        auto put = [&](const char* id, const char* s, Kind k) {
            const float bw = button_width(s);
            const bool hit = button(id, ImVec2(x, p.y), ImVec2(bw, bh), s, k);
            focus_on(id);
            x += bw + 10 * S;
            return hit;
        };
        const bool replace = put("replace", "Replace", Kind::Primary), mine = put("mine", "Keep mine", Kind::Quiet);
        if (put("cancel", "Cancel", Kind::Quiet)) leave_view();
        else if (replace || mine) import_pack(replace);
        break;
    }
    }
    columns_end();
    ImGui::SetCursorScreenPos(ImVec2(at.x, std::max(bottom, p.y) + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
    ImGui::PopID();
}

// One step back: from a playlist's name or its removal to the playlist, else to the page.
void App::leave_view()
{
    music_error.clear();
    if (view == View::Name && !naming_new) show(View::List, "rename");
    else if (view == View::Delete) show(View::List, "delete");
    else show(View::Main, view == View::Name ? "new" : view == View::Export ? "export" : view == View::Import ? "import" : at_list);
}
