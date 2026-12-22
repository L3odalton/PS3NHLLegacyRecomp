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

Dark::Dark() : was(C)
{
    C = kDark;
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_WHITE);
}

Dark::~Dark()
{
    C = was;
    ImGui::PopStyleColor();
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
    // The website's icons (web/layout.html), 20 units wide.
    case Icon::Play: {
        const ImVec2 p[] = { at(-4, -6), at(6, 0), at(-4, 6) };
        dl->AddPolyline(p, 3, col, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::Screen:
        dl->AddRect(at(-7, -6), at(7, 3.5f), col, 1 * S, 0, w);
        dl->AddLine(at(-3, 6.5f), at(3, 6.5f), col, w);
        break;
    case Icon::Music: {
        const ImVec2 p[] = { at(-2.5f, 5), at(-2.5f, -5), at(5.5f, -6.5f), at(5.5f, 3) };
        dl->AddPolyline(p, 4, col, 0, w);
        dl->AddCircle(at(-4.5f, 5), 2 * S, col, 0, w);
        dl->AddCircle(at(3.5f, 3), 2 * S, col, 0, w);
        break;
    }
    case Icon::Shield:
        dl->PathLineTo(at(0, -7));
        dl->PathLineTo(at(6, -4.8f));
        dl->PathLineTo(at(6, -0.5f));
        dl->PathBezierCubicCurveTo(at(6, 3.5f), at(3.2f, 6), at(0, 7.2f));
        dl->PathBezierCubicCurveTo(at(-3.2f, 6), at(-6, 3.5f), at(-6, -0.5f));
        dl->PathLineTo(at(-6, -4.8f));
        dl->PathStroke(col, ImDrawFlags_Closed, w);
        break;
    case Icon::Gear:
        dl->AddCircle(c, 2.4f * S, col, 0, w);
        dl->AddCircle(c, 5.2f * S, col, 0, w);
        for (int k = 0; k < 8; k++) {
            const ImVec2 d(std::cos(k * IM_PI / 4), std::sin(k * IM_PI / 4));
            dl->AddLine(c + d * (5.2f * S), c + d * (7.4f * S), col, 2.2f * S);
        }
        break;
    case Icon::Info:
        dl->AddCircle(c, 7 * S, col, 0, w);
        dl->AddLine(at(0, -0.8f), at(0, 3.6f), col, w);
        dl->AddCircleFilled(at(0, -3.4f), 1 * S, col);
        break;
    }
}

bool choice(const char* id, ImVec2 at, ImVec2 size, const char* a, const char* b, bool* first)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = 6 * S, half = std::round(size.x / 2);
    const bool was = *first;
    dl->AddRectFilled(at, at + size, IM_COL32(20, 20, 20, 176), r);
    for (int i = 0; i < 2; i++) {
        const ImVec2 p = at + ImVec2(i * half, 0), sz(i ? size.x - half : half, size.y);
        const bool on = was == !i;
        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton(id, sz, ImGuiButtonFlags_EnableNav)) *first = !i;
        const ImDrawFlags side = i ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft;
        if (on) dl->AddRectFilled(p, p + sz, kWhite, r, side);
        else if (ImGui::IsItemHovered()) dl->AddRectFilled(p, p + sz, IM_COL32(255, 255, 255, 24), r, side);
        ImGui::PopID();
        const std::string s = i ? b : a;
        const Font f = on ? Font::Bold : Font::Regular;
        text(p + (sz - measure(s, 14, f)) * 0.5f, s, 14, on ? rgb(0x141414) : rgb(0xcccccc), f);
    }
    dl->AddRect(at, at + size, rgb(0x888888), r, 0, S);
    return *first != was;
}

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

void cross(ImVec2 c, bool over)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (over) dl->AddRectFilled(c - ImVec2(14 * S, 14 * S), c + ImVec2(14 * S, 14 * S), C.hover, 4 * S);
    dl->AddLine(c - ImVec2(4 * S, 4 * S), c + ImVec2(4 * S, 4 * S), C.dim, 1.2f * S);
    dl->AddLine(c + ImVec2(-4 * S, 4 * S), c + ImVec2(4 * S, -4 * S), C.dim, 1.2f * S);
}

bool toggle(const char* id, ImVec2 at, ImVec2 room, bool* v)
{
    const ImVec2 size(40 * S, 20 * S);
    ImGui::SetCursorScreenPos(at);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_BLACK_TRANS);
    const bool hit = ImGui::InvisibleButton(id, room, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    at = at + ImVec2(room.x - size.x, (room.y - size.y) / 2);
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) {
        const ImVec2 d(4 * S, 4 * S);
        ImGui::GetWindowDrawList()->AddRect(at - d, at + size + d, ImGui::GetColorU32(ImGuiCol_NavCursor), size.y / 2 + d.y, 0, 2 * S);
    }
    if (hit) *v = !*v;
    const bool over = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = size.y / 2;
    if (*v) dl->AddRectFilled(at, at + size, over ? C.fill_hover : C.fill, r);
    else {
        if (over) dl->AddRectFilled(at, at + size, C.hover, r);
        dl->AddRect(at, at + size, C.dim, r, 0, S);
    }
    dl->AddCircleFilled(at + ImVec2(*v ? size.x - r : r, r), *v ? 7 * S : 6 * S, *v ? kWhite : C.dim);
    return hit;
}

int dropdown(const char* id, ImVec2 at, ImVec2 size, const std::string& now, const std::vector<const char*>& names, int chosen)
{
    ImGui::PushID(id);
    const bool open = ImGui::IsPopupOpen("list");
    ImGui::SetCursorScreenPos(at);
    if (ImGui::InvisibleButton("box", size, ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup("list");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, at + size, ImGui::IsItemHovered() || open ? C.hover : C.bg, 4 * S);
    dl->AddRect(at, at + size, C.edge, 4 * S, 0, S);
    text(at + ImVec2(10 * S, (size.y - measure(now, 14).y) / 2), now, 14, C.text);
    const ImVec2 c = at + ImVec2(size.x - 14 * S, size.y / 2), v[] = { c + ImVec2(-3.5f * S, -1.8f * S), c + ImVec2(0, 1.8f * S), c + ImVec2(3.5f * S, -1.8f * S) };
    dl->AddPolyline(v, 3, C.text, 0, 1.3f * S);

    // Below the box, or above it where the window ends.
    const float in = 4 * S, rh = 30 * S, h = names.size() * rh + 2 * in;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float below = at.y + size.y + 2 * S, above = at.y - h - 2 * S;
    ImGui::SetNextWindowPos(ImVec2(at.x, below + h <= vp->Pos.y + vp->Size.y ? below : std::max(vp->Pos.y, above)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, C.panel);
    ImGui::PushStyleColor(ImGuiCol_Border, C.edge);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 6 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S);
    int picked = -1;
    if (ImGui::BeginPopup("list")) {
        const ImVec2 o = ImGui::GetCursorScreenPos(), row(size.x - 2 * in, rh);
        ImGui::Dummy(ImVec2(size.x, h));
        for (int i = 0; i < (int)names.size(); i++) {
            const ImVec2 a = o + ImVec2(in, in + i * rh);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("name", row, ImGuiButtonFlags_EnableNav)) picked = i;
            ImGui::PopID();
            if (i == std::max(chosen, 0)) ImGui::SetItemDefaultFocus();
            if (i == chosen || ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(a, a + row, i == chosen ? C.fill : C.hover, 4 * S);
            text(a + ImVec2(7 * S, (rh - measure(names[i], 14).y) / 2), names[i], 14, i == chosen ? kWhite : C.text);
        }
        if (picked >= 0) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return picked;
}

bool menu_item(const char* id, ImVec2 at, ImVec2 size, Icon i, const std::string& label, bool chosen)
{
    const ImVec2 in(8 * S, 3 * S);          // room for the selection's frame
    ImGui::SetCursorScreenPos(at + in);
    const bool hit = ImGui::InvisibleButton(id, size - in * 2, ImGuiButtonFlags_EnableNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered()) dl->AddRectFilled(at + in, at + size - in, C.hover, 4 * S);
    if (chosen) dl->AddRectFilled(at, at + ImVec2(3 * S, size.y), C.accent);
    icon(i, at + ImVec2(29 * S, size.y / 2), C.text);
    const Font f = chosen ? Font::Bold : Font::Regular;
    text(at + ImVec2(50 * S, (size.y - measure(label, 14, f).y) / 2), label, 14, C.text, f);
    return hit;
}

bool field(const char* id, ImVec2 at, ImVec2 size, std::string* v, const char* example, bool controller, bool capitals, bool blanks)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, at + size, C.bg, 4 * S);
    bool hit = false, on = false;
    ImGui::SetCursorScreenPos(at);
    if (controller) {
        hit = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
        const std::string s = v->empty() ? example : *v;
        text(at + ImVec2(14 * S, (size.y - measure(s, 16).y) / 2), s, 16, v->empty() ? C.edge : C.text);
    } else {
        char b[128];
        snprintf(b, sizeof b, "%s", v->c_str());
        ImGui::PushFont(font(Font::Regular), font_px(16));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * S, (size.y - ImGui::GetFontSize()) / 2));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, C.edge);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_BLACK_TRANS);
        ImGui::SetNextItemWidth(size.x);
        ImGui::PushID(id);
        hit = ImGui::InputTextWithHint("##v", example, b, sizeof b, ImGuiInputTextFlags_EnterReturnsTrue | (blanks ? 0 : ImGuiInputTextFlags_CharsNoBlank) |
                                       (capitals ? ImGuiInputTextFlags_CharsUppercase : 0));
        ImGui::PopID();
        on = ImGui::IsItemActive();
        *v = b;
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        ImGui::PopFont();
    }
    dl->AddRect(at, at + size, on ? C.accent : C.edge, 4 * S, 0, on ? 2 * S : S);
    return hit;
}

bool note(const char* id, ImVec2 at, ImVec2 size, std::string* v, const char* example, bool controller, bool* writing)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pad(12 * S, 10 * S);
    dl->AddRectFilled(at, at + size, C.bg, 4 * S);
    bool hit = false, on = false;
    ImGui::SetCursorScreenPos(at);
    if (controller) {
        hit = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
        // The end of a long text is what is being written.
        const float w = size.x - 2 * pad.x, over = std::max(0.0f, measure(*v, 14, Font::Regular, w).y - (size.y - 2 * pad.y));
        dl->PushClipRect(at + pad, at + size - pad, true);
        if (!v->empty()) text(at + pad - ImVec2(0, over), *v, 14, C.text, Font::Regular, w);
        dl->PopClipRect();
    } else {
        static char b[2001];
        snprintf(b, sizeof b, "%s", v->c_str());
        ImGui::PushFont(font(Font::Regular), font_px(14));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4 * S);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_BLACK_TRANS);
        ImGui::PushID(id);
        ImGui::InputTextMultiline("##v", b, sizeof b, size, ImGuiInputTextFlags_WordWrap);
        ImGui::PopID();
        on = ImGui::IsItemActive();
        // Escape leaves the text; the library would also take back what was written.
        if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) *v = b;
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
        ImGui::PopFont();
    }
    *writing = on;
    if (v->empty() && !on) text(at + pad, example, 14, C.dim);
    dl->AddRect(at, at + size, on ? C.accent : C.edge, 4 * S, 0, on ? 2 * S : S);
    return hit;
}

// Colour and letters as on the website (web.go: tone, initials).
void wordmark(ImVec2 at)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    at = ImVec2(std::round(at.x), std::round(at.y));
    const float w = 190 * S, h = std::round(62 * S), bar = std::round(70 * S), end = std::round(100 * S);
    // The three letters are made of straight pieces only, so they are drawn and sharp at any size.
    static const ImVec2 kPieces[][4] = {
        { { 0, 0 }, { 19, 0 }, { 19, 62 }, { 0, 62 } }, { { 42, 0 }, { 61, 0 }, { 61, 62 }, { 42, 62 } }, { { 0, 0 }, { 19, 0 }, { 61, 62 }, { 42, 62 } },
        { { 71, 0 }, { 90, 0 }, { 90, 62 }, { 71, 62 } }, { { 112, 0 }, { 131, 0 }, { 131, 62 }, { 112, 62 } }, { { 89, 22 }, { 113, 22 }, { 113, 38 }, { 89, 38 } },
        { { 141, 0 }, { 160, 0 }, { 160, 62 }, { 141, 62 } }, { { 159, 46 }, { 190, 46 }, { 190, 62 }, { 159, 62 } } };
    auto letters = [&](ImVec2 o, ImU32 col) {
        for (const auto& p : kPieces) {
            ImVec2 q[4];
            for (int i = 0; i < 4; i++) q[i] = ImVec2(o.x + std::round(p[i].x * S), o.y + std::round(p[i].y * S));
            dl->AddConvexPolyFilled(q, 4, col);
        }
    };
    for (int i = 1; i <= 4; i++) {
        const ImVec2 o = at + ImVec2(0, i * S);
        letters(o, IM_COL32(0, 0, 0, 40));
        dl->AddRectFilled(o + ImVec2(0, bar), o + ImVec2(w, end), IM_COL32(0, 0, 0, 40));
    }
    const float half = std::round(h / 2);
    auto metal = [&](float y0, float y1, ImU32 from, ImU32 to) {
        dl->PushClipRect(at + ImVec2(-S, y0), at + ImVec2(w + S, y1), true);
        const int first = dl->VtxBuffer.Size;
        letters(at, IM_COL32_WHITE);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, at + ImVec2(0, y0), at + ImVec2(0, y1), from, to);
        dl->PopClipRect();
    };
    metal(0, half, IM_COL32(255, 255, 255, 255), IM_COL32(214, 219, 225, 255));
    metal(half, h, IM_COL32(168, 175, 184, 255), IM_COL32(238, 241, 244, 255));
    dl->AddRectFilled(at + ImVec2(0, bar), at + ImVec2(w, end), IM_COL32(200, 16, 46, 255));
    const char* kName = "LEGACY";
    const float gap = 4 * S;
    float room = -gap;
    for (const char* c = kName; *c; c++) room += measure(std::string(1, *c), 18, Font::Bold).x + gap;
    float x = at.x + (w - room) / 2;
    const float y = at.y + (bar + end - measure(kName, 18, Font::Bold).y) / 2;
    for (const char* c = kName; *c; c++) {
        for (int twice = 0; twice < 2; twice++) text(ImVec2(x + twice * S * .8f, y), std::string(1, *c), 18, IM_COL32_WHITE, Font::Bold);   // heavier than the font
        x += measure(std::string(1, *c), 18, Font::Bold).x + gap;
    }
}

void avatar(ImVec2 c, const std::string& name)
{
    static constexpr ImU32 kTone[] = { rgb(0x0f6cbd), rgb(0x8764b8), rgb(0xc239b3), rgb(0x986f0b), rgb(0x038387), rgb(0xca5010) };
    unsigned sum = 0;
    for (unsigned char ch : name) sum += ch;
    ImGui::GetWindowDrawList()->AddCircleFilled(c, 14 * S, kTone[sum % 6]);
    std::string s = name.substr(0, 2);
    for (char& ch : s) if (ch >= 'a' && ch <= 'z') ch -= 32;
    text(c - measure(s, 11, Font::Bold) * 0.5f, s, 11, kWhite, Font::Bold);
}

bool title_button(const char* id, ImVec2 at, ImVec2 size, Icon i, bool nav)
{
    ImGui::SetCursorScreenPos(at);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_WHITE);     // the bar is dark in both themes
    const bool hit = ImGui::InvisibleButton(id, size, nav ? ImGuiButtonFlags_EnableNav : 0);
    ImGui::PopStyleColor();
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
