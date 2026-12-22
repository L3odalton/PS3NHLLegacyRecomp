// The page Graphics: [video] in nhl_settings.ini. Every change is saved at once and counts
// from the next start of the game.
#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "../ini.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"

using namespace look;

namespace {
struct Setting { const char* id; const char* label; const char* key; std::vector<const char*> names, values; };
const Setting kMode = { "g0", "Display mode", "fullscreen", { "Fullscreen", "Windowed" }, { "1", "0" } };
const Setting kScale = { "g1", "Render resolution", "render_scale", { "Native", "4K", "1440p", "1080p", "720p", "480p", "360p" },
                         { "native", "3", "2", "1.5", "1", "0.6667", "0.5" } };
const Setting kQuality[] = { { "g5", "Anti-aliasing", "msaa", { "Off", "2x", "4x", "8x" }, { "0", "2", "4", "8" } },
                             { "g6", "Texture filtering", "aniso", { "Off", "2x", "4x", "8x", "16x" }, { "1", "2", "4", "8", "16" } },
                             { "g7", "Shadows", "shadow_scale", { "Low", "High", "Ultra" }, { "1", "2", "4" } },
                             { "g8", "Lighting and effects", "fx_scale", { "Low", "High", "Ultra" }, { "1", "2", "4" } } };
const std::vector<const char*> kRates = { "30 fps", "60 fps", "120 fps" }, kPresets = { "Low", "Medium", "High", "Ultra" };
constexpr const char* kPreset[][4] = { { "0", "1", "1", "1" }, { "2", "8", "2", "2" }, { "4", "16", "2", "4" }, { "8", "16", "4", "4" } };   // as kQuality

// What counts where the file says nothing. The game's own defaults are the PS3's in part, so
// they are written down before the first start.
constexpr const char* kDefaults[][2] = { { "fullscreen", "1" }, { "render_scale", "native" }, { "hz60", "0" }, { "frame_cap", "0" }, { "frame_skip", "0" },
                                         { "vrr", "1" }, { "msaa", "4" }, { "aniso", "16" }, { "shadow_scale", "2" }, { "fx_scale", "4" },
                                         { "ice_bounce", "1" }, { "no_crowd", "0" } };

// Which of the values it is; -1: one that was written by hand.
int index_of(const Setting& s, const std::string& v)
{
    for (size_t i = 0; i < s.values.size(); i++)
        if (v == s.values[i] || (atof(v.c_str()) != 0 && atof(v.c_str()) == atof(s.values[i]))) return (int)i;
    return -1;
}
}  // namespace

void App::load_video()
{
    const std::wstring f = (dir / "nhl_settings.ini").wstring();
    Ini ini;
    const bool there = ini.load(f);
    bool missing = false;
    for (const auto& [key, value] : kDefaults) {
        video[key] = ini.get("video", key);
        if (!video[key].empty()) continue;
        ini.set("video", key, video[key] = value);
        missing = true;
    }
    if (there && missing) ini.save(f, kIniHead);
}

void App::set_video(const std::vector<std::pair<const char*, const char*>>& values)
{
    const std::wstring f = (dir / "nhl_settings.ini").wstring();
    Ini ini;
    const bool there = ini.load(f);
    for (const auto& [key, value] : values) ini.set("video", key, video[key] = value);
    if (there) ini.save(f, kIniHead);
}

void App::draw_graphics(ImVec2 o, ImVec2 size)
{
    if (std::exchange(enter, false)) jump("g0");
    ImGui::SetCursorScreenPos(o);
    ImGui::BeginChild("graphics", size, ImGuiChildFlags_NavFlattened);      // scrolls when the window is small
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float room = size.x - 80 * S, gap = 16 * S, rh = 50 * S, pad = 16 * S;
    const bool two = room >= 600 * S;
    const float w = std::min(two ? std::floor((room - gap) / 2) : room, 520 * S);
    text(at, "Graphics", 26, C.text, Font::Bold);

    ImVec2 p;
    int row = 0, column = -1;
    auto card = [&](ImVec2 a, const char* title, int rows) {
        text(a, title, 14, C.text, Font::Bold);
        p = a + ImVec2(0, 28 * S);
        panel(p, p + ImVec2(w, rows * rh));
        row = 0;
        column = two ? column + 1 : 0;
    };
    auto next = [&](const char* label) {        // returns the row's right edge, half way down
        if (row++) {
            ImGui::GetWindowDrawList()->AddLine(p + ImVec2(pad, 0), p + ImVec2(w - pad, 0), C.line, S);
        }
        text(p + ImVec2(pad, (rh - measure(label, 14).y) / 2), label, 14, C.text);
        const ImVec2 r = p + ImVec2(w - pad, rh / 2);
        p.y += rh;
        return r;
    };
    const ImVec2 box(116 * S, 32 * S);
    auto pick = [&](const char* id, const char* label, const std::string& now, const std::vector<const char*>& names, int chosen) {
        const int n = dropdown(id, next(label) - ImVec2(box.x, box.y / 2), box, now, names, chosen);
        place(id, column);
        return n;
    };
    auto setting = [&](const Setting& s) {
        const int i = index_of(s, video[s.key]);
        if (const int n = pick(s.id, s.label, i < 0 ? video[s.key] : s.names[i], s.names, i); n >= 0) set_video({ { s.key, s.values[n] } });
    };
    auto on_off = [&](const char* id, const char* label, const char* key, const char* on, const char* off) {
        bool v = on[0] == '0' ? video[key] == on : video[key] != off;
        if (toggle(id, next(label) - ImVec2(box.x, box.y / 2), box, &v)) set_video({ { key, v ? on : off } });
        place(id, column);
    };

    columns_begin();
    const ImVec2 left = at + ImVec2(0, 48 * S);
    card(left, "Display", 4);
    setting(kMode);
    setting(kScale);
    const int rate = video["frame_cap"] == "30" ? 0 : video["hz60"] == "1" ? 2 : 1;
    // At 30 fps, frames that would show the same game state again are left out as well.
    if (const int n = pick("g2", "Frame rate limit", kRates[rate], kRates, rate); n >= 0)
        set_video({ { "frame_cap", n == 0 ? "30" : "0" }, { "hz60", n == 2 ? "1" : "0" }, { "frame_skip", n == 0 ? "1" : "0" } });
    on_off("g3", "Variable refresh rate", "vrr", "1", "0");

    card(two ? left + ImVec2(w + gap, 0) : ImVec2(left.x, p.y + 24 * S), "Quality", 7);
    int preset = -1;
    for (int i = 0; i < (int)std::size(kPreset); i++) {
        bool same = true;
        for (size_t k = 0; k < std::size(kQuality); k++) same &= index_of(kQuality[k], video[kQuality[k].key]) == index_of(kQuality[k], kPreset[i][k]);
        if (same) preset = i;
    }
    if (const int n = pick("g4", "Preset", preset < 0 ? "Custom" : kPresets[preset], kPresets, preset); n >= 0)
        set_video({ { "msaa", kPreset[n][0] }, { "aniso", kPreset[n][1] }, { "shadow_scale", kPreset[n][2] }, { "fx_scale", kPreset[n][3] } });
    for (const Setting& s : kQuality) setting(s);
    on_off("g9", "Ice lighting", "ice_bounce", "1", "0");
    on_off("g10", "Crowd", "no_crowd", "0", "2");

    columns_end();

    ImGui::SetCursorScreenPos(ImVec2(at.x, std::max(p.y, left.y) + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
}
