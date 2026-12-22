#include "look.h"

#include <cmath>
#include <map>

#include "imgui_internal.h"
#include "plat.h"

namespace look {
namespace {
constexpr ImU32 rgb(unsigned v) { return IM_COL32(v >> 16, (v >> 8) & 255, v & 255, 255); }
constexpr Colors kDark = { rgb(0x1f1f1f), rgb(0x141414), rgb(0x0a0a0a), rgb(0x292929), rgb(0x2e2e2e), rgb(0x3d3d3d), rgb(0x666666),
                           rgb(0xffffff), rgb(0xadadad), rgb(0x479ef5), rgb(0x115ea3), rgb(0x0f6cbd), rgb(0xe37d80), rgb(0x54b054) };
constexpr Colors kLight = { rgb(0xffffff), rgb(0xf5f5f5), rgb(0x1f1f1f), rgb(0xffffff), rgb(0xf5f5f5), rgb(0xe0e0e0), rgb(0xd1d1d1),
                            rgb(0x242424), rgb(0x616161), rgb(0x115ea3), rgb(0x0f6cbd), rgb(0x115ea3), rgb(0xb10e1c), rgb(0x0e700e) };
constexpr ImU32 kWhite = IM_COL32_WHITE;
ImFont* g_font[2] = {};
float g_font_scale = 1;

ImFont* font(Font f) { return g_font[(int)f] ? g_font[(int)f] : ImGui::GetFont(); }
float font_px(float css) { return std::round(css * g_font_scale * S); }
ImU32 fade(ImU32 c, float a) { return (c & ~IM_COL32_A_MASK) | ((ImU32)(((c >> IM_COL32_A_SHIFT) & 255) * a) << IM_COL32_A_SHIFT); }
}  // namespace

Colors C = kDark;
bool light = false;
float S = 1;

void set_theme(bool l)
{
    light = l;
    C = l ? kLight : kDark;
    ImGuiStyle& st = ImGui::GetStyle();
    auto v = [](ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); };
    st.Colors[ImGuiCol_WindowBg] = v(C.bg);
    st.Colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    st.Colors[ImGuiCol_Text] = v(C.text);
    st.Colors[ImGuiCol_NavCursor] = v(l ? C.text : kWhite);
    st.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    st.Colors[ImGuiCol_ScrollbarGrab] = v(C.edge);
    st.Colors[ImGuiCol_ScrollbarGrabHovered] = v(C.dim);
    st.Colors[ImGuiCol_ScrollbarGrabActive] = v(C.dim);
}

void load_fonts()
{
    const plat::Fonts f = plat::fonts();
    g_font_scale = f.scale;
    std::error_code ec;
    ImFontAtlas* a = ImGui::GetIO().Fonts;
    if (plat::fs::exists(f.regular, ec)) g_font[0] = a->AddFontFromFileTTF(plat::utf8(f.regular).c_str());
    if (plat::fs::exists(f.bold, ec)) g_font[1] = a->AddFontFromFileTTF(plat::utf8(f.bold).c_str());
}

void begin_frame(float scale)
{
    S = scale;
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowPadding = st.ItemSpacing = ImVec2(0, 0);
    st.WindowBorderSize = st.ChildBorderSize = 0;
    st.FrameRounding = 4 * S;
    st.ScrollbarSize = 10 * S;
    st.ScrollbarRounding = 5 * S;
}

ImVec2 measure(const std::string& s, float size, Font f, float wrap)
{
    return font(f)->CalcTextSizeA(font_px(size), FLT_MAX, wrap, s.data(), s.data() + s.size());
}

ImVec2 text(ImVec2 at, const std::string& s, float size, ImU32 col, Font f, float wrap)
{
    at = ImVec2(std::round(at.x), std::round(at.y - S));   // the font sits low in its line
    ImGui::GetWindowDrawList()->AddText(font(f), font_px(size), at, col, s.data(), s.data() + s.size(), wrap);
    return measure(s, size, f, wrap);
}

std::string shorten(const std::string& s, float size, float width)
{
    if (measure(s, size).x <= width) return s;
    // The start (the drive) and the end (the folder itself) are what one looks for.
    auto whole = [&](size_t i) { while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++; return i; };
    const size_t head = whole(std::min<size_t>(3, s.size()));
    for (size_t cut = whole(head + 1); cut < s.size(); cut = whole(cut + 1)) {
        const std::string t = s.substr(0, head) + "..." + s.substr(cut);
        if (measure(t, size).x <= width) return t;
    }
    return s;
}

float button_width(const std::string& label) { return std::round(measure(label, 14, Font::Bold).x + 30 * S); }

bool button(const char* id, ImVec2 at, ImVec2 size, const std::string& label, Kind kind, bool enabled, float text_size)
{
    ImGui::SetCursorScreenPos(at);
    ImGui::BeginDisabled(!enabled);
    const bool hit = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    const bool over = ImGui::IsItemHovered();
    ImGui::EndDisabled();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float a = enabled ? 1.0f : 0.5f;
    const ImVec2 b = at + size;
    if (kind == Kind::Primary) dl->AddRectFilled(at, b, fade(over ? C.fill_hover : C.fill, a), 4 * S);
    else {
        if (over) dl->AddRectFilled(at, b, C.hover, 4 * S);
        dl->AddRect(at, b, fade(C.edge, a), 4 * S);
    }
    const ImVec2 t = measure(label, text_size, Font::Bold);
    text(at + (size - t) * 0.5f, label, text_size, fade(kind == Kind::Primary ? kWhite : C.text, a), Font::Bold);
    return hit;
}

float check_width(const std::string& label) { return measure(label, 14).x + 26 * S; }

bool check(const char* id, ImVec2 at, const std::string& label, bool* v)
{
    const float h = 24 * S, box = 18 * S;
    ImGui::SetCursorScreenPos(at);
    const bool hit = ImGui::InvisibleButton(id, ImVec2(check_width(label), h), ImGuiButtonFlags_EnableNav);
    if (hit) *v = !*v;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = at + ImVec2(0, (h - box) / 2), b = a + ImVec2(box, box);
    if (*v) {
        dl->AddRectFilled(a, b, C.fill, 4 * S);
        tick(a + ImVec2(3 * S, 3 * S), 12 * S, kWhite);
    } else {
        if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, C.hover, 4 * S);
        dl->AddRect(a, b, C.edge, 4 * S);
    }
    text(at + ImVec2(26 * S, (h - measure(label, 14).y) / 2), label, 14, C.text);
    return hit;
}

void panel(ImVec2 a, ImVec2 b)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, C.panel, 12 * S);
    dl->AddRect(a, b, C.line, 12 * S);
}

void progress(ImVec2 at, float width, double frac)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = 6 * S;
    dl->AddRectFilled(at, at + ImVec2(width, h), C.line, h / 2);
    const float w = width * (float)std::clamp(frac, 0.0, 1.0);
    if (w >= h) dl->AddRectFilled(at, at + ImVec2(w, h), C.accent, h / 2);
}

void tick(ImVec2 at, float size, ImU32 col)
{
    const ImVec2 p[] = { at + ImVec2(size * .1f, size * .55f), at + ImVec2(size * .38f, size * .83f), at + ImVec2(size * .9f, size * .2f) };
    ImGui::GetWindowDrawList()->AddPolyline(p, 3, col, 0, 1.6f * S);
}

void icon(Icon i, ImVec2 c, ImU32 col)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    c = ImVec2(std::floor(c.x) + .5f, std::floor(c.y) + .5f);
    const float w = 1.4f * S, r = 5 * S;
    auto at = [&](float x, float y) { return c + ImVec2(x * S, y * S); };
    switch (i) {
    case Icon::Sun:
        dl->AddCircle(c, 3.6f * S, col, 0, w);
        for (int k = 0; k < 8; k++) {
            const ImVec2 d(std::cos(k * IM_PI / 4), std::sin(k * IM_PI / 4));
            dl->AddLine(c + d * (6.2f * S), c + d * (8.2f * S), col, w);
        }
        break;
    case Icon::Moon:
        dl->PathArcTo(c, 7 * S, -0.25f * IM_PI + 0.35f, 1.25f * IM_PI + 0.55f, 32);
        dl->PathBezierCubicCurveTo(at(-3.5f, 1.5f), at(1.5f, 4.5f), at(6.95f, -0.9f));
        dl->PathStroke(col, 0, w);
        break;
    case Icon::Minimize: dl->AddLine(c - ImVec2(r, 0), c + ImVec2(r, 0), col, S); break;
    case Icon::Maximize: dl->AddRect(c - ImVec2(r, r), c + ImVec2(r, r), col, 1 * S, 0, S); break;
    case Icon::Restore:
        dl->AddRect(at(-5, -3), at(3, 5), col, 1 * S, 0, S);
        dl->AddLine(at(-3, -5), at(5, -5), col, S);
        dl->AddLine(at(5, -5), at(5, 3), col, S);
        break;
    case Icon::Close:
        dl->AddLine(c - ImVec2(r, r), c + ImVec2(r, r), col, S);
        dl->AddLine(c + ImVec2(-r, r), c + ImVec2(r, -r), col, S);
        break;
    case Icon::Folder: {
        const ImVec2 p[] = { at(-8, 6), at(-8, -6), at(-2, -6), at(0, -3), at(8, -3), at(8, 6) };
        dl->AddPolyline(p, 6, col, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::File: {
        const ImVec2 p[] = { at(-6, 8), at(-6, -8), at(2, -8), at(6, -4), at(6, 8) };
        dl->AddPolyline(p, 5, col, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::Drive:
        dl->AddRect(at(-8, -4), at(8, 5), col, 2 * S, 0, w);
        dl->AddCircleFilled(at(5, 1.5f), 1.2f * S, col);
        break;
    }
}

bool title_button(const char* id, ImVec2 at, ImVec2 size, Icon i, bool nav)
{
    ImGui::SetCursorScreenPos(at);
    const bool hit = ImGui::InvisibleButton(id, size, nav ? ImGuiButtonFlags_EnableNav : 0);
    ImU32 col = kWhite;
    if (ImGui::IsItemHovered()) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (i == Icon::Close) dl->AddRectFilled(at, at + size, rgb(0xc42b1c));
        else dl->AddRectFilled(at, at + size, IM_COL32(255, 255, 255, 24), nav ? 4 * S : 0);
    }
    icon(i, at + size * 0.5f, col);
    return hit;
}

float hint(ImVec2 right, const char* key, const char* what)
{
    const ImVec2 t = measure(what, 13), k = measure(key, 12, Font::Bold);
    const float d = std::max(20 * S, k.x + 12 * S), w = t.x + d + 6 * S;
    const ImVec2 a(right.x - w, right.y - 10 * S);
    ImGui::GetWindowDrawList()->AddRect(a, a + ImVec2(d, 20 * S), C.dim, 10 * S);
    text(a + ImVec2((d - k.x) / 2, (20 * S - k.y) / 2), key, 12, C.dim, Font::Bold);
    text(ImVec2(right.x - t.x, right.y - t.y / 2), what, 13, C.dim);
    return w;
}
}  // namespace look
