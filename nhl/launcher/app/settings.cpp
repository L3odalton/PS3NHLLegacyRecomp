// The pages Settings and Help: the servers this launcher knows (lcconnect servers), the
// installation and its repair, the problem report (../bug_report.cpp, sent by lcconnect report)
// and the keyboard's keys in the game.
#include <SDL3/SDL.h>

#include <algorithm>
#include <utility>

#include "../bug_report.h"
#include "../ini.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"
#include "plat.h"

using namespace look;
namespace fs = std::filesystem;

namespace {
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

std::vector<std::string> split(const std::string& s)
{
    std::vector<std::string> out;
    for (size_t a = 0; a < s.size();) {
        const size_t b = std::min(s.find(',', a), s.size());
        if (b > a) out.push_back(s.substr(a, b - a));
        a = b + 1;
    }
    return out;
}

// The keys of the game, libs/input/cellPad.c and the game window (nhl/main.cpp).
struct Keys { const char* what; std::vector<const char*> keys; };
const std::vector<Keys> kKeys = {
    { "Left stick", { "W", "A", "S", "D" } },   { "D-pad", { "<", "^", "v", ">" } },        // drawn as arrows
    { "", { "K", "L", "J", "I" } },      // drawn as shapes
    { "L1  R1  L2  R2", { "Q", "E", "1", "2" } }, { "Start, Select", { "Enter", "Tab" } },
    { "Fullscreen", { "F11" } }, { "Capture a problem", { "F9" } }, { "Quit", { "Esc" } } };

constexpr size_t kArrows = 1, kShapes = 2;

// The cards of a page: a title, a box and rows with a line between them.
struct Cards {
    static constexpr float kRow = 50, kPad = 16;
    float w;
    ImVec2 p{};
    int row = 0;
    void open(ImVec2 at, const char* title, float height)
    {
        text(at, title, 14, C.text, Font::Bold);
        p = at + ImVec2(0, 28 * S);
        panel(p, p + ImVec2(w, height));
        row = 0;
    }
    // Returns the row's right edge, half way down. more: a second line, in a small font.
    ImVec2 next(const std::string& label, const std::string& more = {}, float right = 0)
    {
        const float rh = kRow * S, pad = kPad * S;
        if (row++) ImGui::GetWindowDrawList()->AddLine(p + ImVec2(pad, 0), p + ImVec2(w - pad, 0), C.line, S);
        if (more.empty()) text(p + ImVec2(pad, (rh - measure(label, 14).y) / 2), label, 14, C.text);
        else {
            text(p + ImVec2(pad, 6 * S), label, 14, C.text);
            text(p + ImVec2(pad, 27 * S), more.find('\\') != std::string::npos ? shorten(more, 12, w - 2 * pad - right) : cut(more, 12, w - 2 * pad - right), 12, C.dim);
        }
        const ImVec2 r = p + ImVec2(w - pad, rh / 2);
        p.y += rh;
        return r;
    }
};
}  // namespace

// ---- the servers ------------------------------------------------------------------

// Read when the start page and one of the two pages open.
void App::enter_settings()
{
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    intro = ini.get("game", "skip_intro", "0") != "1";
    european = save_title_id(dir.wstring()) == kTitleIdEu;
    last_server = last_game_server(dir.wstring());
    if (mailing == Mail::Sent) mailing = Mail::None;
    report_error.clear();
    read_news(true);
    look_known();
}

// The server that is set, and it is one of those in the list from now on.
void App::remember_server()
{
    save("online", "server", server);
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    std::string all = ini.get("online", "servers");
    const std::vector<std::string> have = split(all);
    if (std::find(have.begin(), have.end(), server) == have.end()) save("online", "servers", all.empty() ? server : all + "," + server);
}

void App::look_known()
{
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    const std::string more = ini.get("online", "servers");
    known.stop();
    looked.clear();
    // The one that is set comes first: it keeps the address the player typed.
    helper(known, { "servers", "-watch-stdin", "-known=" + server + "," + more }, "servers.log");
}

void App::choose_server(const Server& s)
{
    if (locked() || s.base == base) return;
    account.stop();
    asked.clear();
    leave_server();
    server = s.address;
    base = s.base;
    name = s.name;
    web.clear();
    year = 0;
    remember_server();
    to_sign = online && s.name.empty();     // once the server has answered
    look_up();
}

// Out of the list, and signed out there.
void App::forget_server(const Server& s)
{
    if (forget.on() || s.base == base) return;
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    std::string left;
    for (const std::string& a : split(ini.get("online", "servers"))) if (a != s.address) left += (left.empty() ? "" : ",") + a;
    save("online", "servers", left);
    helper(forget, { "signout", "-watch-stdin", "-server", s.base }, "servers.log");
    const std::string gone = s.base;        // s is in the list
    servers.erase(std::remove_if(servers.begin(), servers.end(), [&](const Server& x) { return x.base == gone; }), servers.end());
}

// ---- the report -------------------------------------------------------------------

// The server of the last game gets it; after an offline game the one that is set.
const App::Server* App::report_target() const
{
    const std::string& to = last_server.empty() ? base : last_server;
    for (const Server& s : servers) if (!to.empty() && s.base == to && !s.name.empty()) return &s;
    return nullptr;
}

void App::report_made()
{
    if (!work_error.empty()) { mailing = Mail::None; report_error = "The report could not be created."; return; }
    if (mail_to.empty()) {
        mailing = Mail::None;
        crashed = false;
        bug_note.clear();
        plat::reveal(report_file);
        return;
    }
    mailing = Mail::Sending;
    mail_reply.clear();
    if (!helper(mail, { "report", "-watch-stdin", "-server", mail_to, "-file", plat::utf8(report_file) }, "report.log")) mail_done();
}

void App::mail_done()
{
    std::error_code ec;
    fs::remove(report_file, ec);
    if (field_of(mail_reply, "linked") == "true" && field_of(mail_reply, "error").empty()) {
        mailing = Mail::Sent;
        crashed = false;
        bug_note.clear();
        return;
    }
    mailing = Mail::None;
    const std::string code = field_of(mail_reply, "code");
    report_error = code == "too_many_reports" ? "Too many reports today." : code == "too_large" ? "The report is too large."
                 : code == "unreachable" || code == "signed_out" || code == "waiting" || code == "blocked" ? words_for(code) : "The report could not be sent.";
}

void App::poll_settings()
{
    std::string l;
    int code = 0;
    while (known.line(l)) if (const std::string b = field_of(l, "address"); !b.empty()) looked.push_back({ b, field_of(l, "server"), field_of(l, "name") });
    if (known.ended(code)) {
        servers.swap(looked);
        for (const Server& s : servers) if (base.empty() && s.address == server) base = s.base;
        std::sort(servers.begin(), servers.end(), [](const Server& a, const Server& b) { return a.address < b.address; });
    }
    while (forget.line(l)) {}
    if (forget.ended(code)) look_known();
    while (mail.line(l)) if (!l.empty()) mail_reply = l;
    if (mail.ended(code)) mail_done();
}

// ---- drawing ----------------------------------------------------------------------

// The setup once more, with the sources it had if they are still there.
void App::repair()
{
    Ini ini;
    ini.load((dir / "nhl_settings.ini").wstring());
    repairing = true;
    game = {};
    update = {};
    std::error_code ec;
    if (const path p = plat::from_utf8(ini.get("launcher", "game_source")); !p.empty() && fs::exists(p, ec)) picked(Pick::Iso, p);
    if (const path p = plat::from_utf8(ini.get("launcher", "update_source")); !p.empty() && fs::exists(p, ec)) picked(Pick::Update, p);
    game.error.clear();         // of an old source; the player has not chosen it now
    update.error.clear();
    check_dir();
    go(Page::Setup, game.src.empty() ? "iso" : update.src.empty() ? "load" : "install");
}

void App::draw_settings(ImVec2 o, ImVec2 size)
{
    if (std::exchange(enter, false)) jump("change");
    ImGui::SetCursorScreenPos(o);
    ImGui::BeginChild("settings", size, ImGuiChildFlags_NavFlattened);
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float room = size.x - 80 * S, gap = 16 * S, bh = 32 * S;
    const bool two = room >= 600 * S;
    Cards c{ std::min(two ? std::floor((room - gap) / 2) : room, 520 * S) };
    text(at, "Settings", 26, C.text, Font::Bold);
    int column = 0;
    auto put = [&](const char* id, const std::string& label, const std::string& more, const char* what, bool on = true) {
        const float bw = button_width(what);
        const ImVec2 r = c.next(label, more, bw + 12 * S);
        const bool hit = button(id, r - ImVec2(bw, bh / 2), ImVec2(bw, bh), what, Kind::Quiet, on);
        place(id, column);
        return hit;
    };

    columns_begin();
    const ImVec2 left = at + ImVec2(0, 48 * S);
    c.open(left, "Online", Cards::kRow * S);
    if (put("change", "Server", server.empty() ? "None" : server, "Change", !locked())) {
        if (server.empty() && servers.empty()) sign(Step::Server);
        else { look_known(); show(View::Servers, "add"); }
    }
    c.open(ImVec2(left.x, c.p.y + 24 * S), "Game", Cards::kRow * S);
    const ImVec2 box(116 * S, bh);
    bool skip = !intro;
    if (toggle("intro", c.next("Skip intro") - ImVec2(box.x, box.y / 2), box, &skip)) { intro = !skip; save("game", "skip_intro", skip ? "1" : "0"); }
    place("intro", column);

    column = two;
    float bottom = c.p.y;
    c.open(two ? left + ImVec2(c.w + gap, 0) : ImVec2(left.x, c.p.y + 24 * S), "Installation", 2 * Cards::kRow * S);
    if (put("open", "Folder", plat::utf8(dir), "Open")) plat::open(dir);
    if (put("repair", "Game files", european ? "European disc, update 1.01" : "US disc, update 1.01", "Repair", !locked() && !getting)) repair();
    columns_end();

    ImGui::SetCursorScreenPos(ImVec2(at.x, std::max(bottom, c.p.y) + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
}

void App::draw_servers(ImVec2 o, ImVec2 size)
{
    ImGuiContext& g = *ImGui::GetCurrentContext();
    // With the mouse the selection shows nowhere and may count as the menu's.
    if ((!ImGui::GetIO().NavVisible || (area != Area::Menu && area != Area::Bar)) && !had_popup && g.OpenPopupStack.empty()
        && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        stepped_back = true;
        leave_view();
        jumping = true;
    }
    if (std::exchange(enter, false)) jump(servers.empty() ? "add" : "s0");
    ImGui::SetCursorScreenPos(o);
    ImGui::BeginChild("servers", size, ImGuiChildFlags_NavFlattened);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float bh = 32 * S, rh = Cards::kRow * S, pad = Cards::kPad * S, w = std::min(size.x - 80 * S, 1056 * S);

    ImGui::SetCursorScreenPos(at + ImVec2(-6 * S, 0));
    if (ImGui::InvisibleButton("up", ImVec2(28 * S, bh), ImGuiButtonFlags_EnableNav)) leave_view();
    if (ImGui::IsItemHovered()) dl->AddRectFilled(at + ImVec2(-6 * S, 0), at + ImVec2(22 * S, bh), C.hover, 4 * S);
    const ImVec2 v = at + ImVec2(8 * S, bh / 2), way[] = { v + ImVec2(3 * S, -5.5f * S), v + ImVec2(-2.5f * S, 0), v + ImVec2(3 * S, 5.5f * S) };
    dl->AddPolyline(way, 3, C.dim, 0, 1.6f * S);
    text(at + ImVec2(30 * S, 0), "Server", 26, C.text, Font::Bold);
    const float bw = button_width("Add server");
    const bool add = button("add", at + ImVec2(w - bw, 0), ImVec2(bw, bh), "Add server", Kind::Quiet, !locked());
    focus_on("add");

    const ImVec2 p = at + ImVec2(0, 52 * S);
    if (!servers.empty()) panel(p, p + ImVec2(w, servers.size() * rh));
    int take = -1, gone = -1;
    // X when it is let go: while it is down the library takes the selection away.
    static int aimed = -1;                  // the row it was on before
    const bool x_down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceLeft), x_up = ImGui::IsKeyReleased(ImGuiKey_GamepadFaceLeft);
    if (x_up && aimed < (int)servers.size()) gone = aimed;
    if (!x_down) aimed = -1;
    removable = false;
    for (int i = 0; i < (int)servers.size(); i++) {
        const Server& s = servers[i];
        const ImVec2 a = p + ImVec2(0, i * rh), x = a + ImVec2(w - pad - 8 * S, rh / 2), in(6 * S, 4 * S), dot = a + ImVec2(pad + 9 * S, rh / 2);
        const std::string id = "s" + std::to_string(i);
        const bool now = s.base == base;
        if (i) dl->AddLine(a + ImVec2(pad, 0), a + ImVec2(w - pad, 0), C.line, S);
        ImGui::SetCursorScreenPos(a + in);
        const bool hit = ImGui::InvisibleButton(id.c_str(), ImVec2(w, rh) - in * 2, ImGuiButtonFlags_EnableNav);
        const bool over = !now && ImGui::IsItemHovered() && ImGui::GetIO().MousePos.x > x.x - 18 * S;
        focus_on(id.c_str());
        if (ImGui::IsItemHovered() && !over) dl->AddRectFilled(a + in, a + ImVec2(w, rh) - in, C.hover, 4 * S);
        if (ImGui::IsItemFocused() && !now) {
            removable = true;
            if (!x_down) aimed = i;
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) gone = i;
        }
        if (hit) (over && ImGui::IsMouseReleased(0) ? gone : take) = i;
        dl->AddCircle(dot, 8.5f * S, now ? C.accent : C.dim, 0, now ? 1.5f * S : S);
        if (now) dl->AddCircleFilled(dot, 4.5f * S, C.accent);
        const float tw = w - 2 * pad - 70 * S;
        text(a + ImVec2(pad + 30 * S, 6 * S), cut(s.address, 14, tw), 14, C.text);
        text(a + ImVec2(pad + 30 * S, 27 * S), s.name.empty() ? "Not signed in" : cut(s.name, 12, tw), 12, C.dim);
        if (now) continue;
        if (over) dl->AddRectFilled(x - ImVec2(14 * S, 14 * S), x + ImVec2(14 * S, 14 * S), C.hover, 4 * S);
        dl->AddLine(x - ImVec2(4 * S, 4 * S), x + ImVec2(4 * S, 4 * S), C.dim, 1.2f * S);
        dl->AddLine(x + ImVec2(-4 * S, 4 * S), x + ImVec2(4 * S, -4 * S), C.dim, 1.2f * S);
    }
    ImGui::SetCursorScreenPos(p + ImVec2(0, servers.size() * rh + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();

    if (add) { server_was = server; sign(Step::Server); }
    else if (gone >= 0 && !forget.on()) {
        const bool with_keys = !ImGui::IsMouseReleased(0);
        forget_server(servers[gone]);
        focus = servers.empty() ? "add" : "s" + std::to_string(std::min(gone, (int)servers.size() - 1));
        jumping = with_keys;
    } else if (take >= 0) choose_server(Server(servers[take]));
}

void App::draw_help(ImVec2 o, ImVec2 size)
{
    ImGuiContext& g = *ImGui::GetCurrentContext();
    static bool writing = false;            // the text had the keyboard in the last frame
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && writing) stepped_back = true;
    if (keys && g.OpenPopupStack.empty() && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        stepped_back = true;
        keys = false;
        jump("note");
    }
    if (std::exchange(enter, false)) jump(pad_used ? "note" : "send");
    ImGui::SetCursorScreenPos(o);
    ImGui::BeginChild("help", size, ImGuiChildFlags_NavFlattened);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(40 * S, 28 * S);
    const float room = size.x - 80 * S, gap = 16 * S, bh = 32 * S, pad = Cards::kPad * S;
    const bool two = room >= 600 * S;
    Cards c{ std::min(two ? std::floor((room - gap) / 2) : room, 520 * S) };
    text(at, "Help", 26, C.text, Font::Bold);

    columns_begin();
    if (keys && pad_used) columns_free();
    // A second button in a row is in a column of its own, where the other rows are the same.
    auto put = [&](const char* id, const char* beside = nullptr) {
        place(id, 0);
        columns.resize(std::max<size_t>(columns.size(), 2));
        columns[1].push_back(beside ? beside : id);
    };

    const ImVec2 left = at + ImVec2(0, 48 * S);
    static float card = 0;                  // of the last frame; what is in it decides
    c.open(left, "Report a problem", card);
    const float in = c.w - 2 * pad, top = c.p.y;
    ImVec2 p = c.p + ImVec2(pad, 14 * S);
    if (note("note", p, ImVec2(in, 92 * S), &bug_note, "What happened?", pad_used, &writing)) { keys = true; jump("k0"); }
    put("note");
    if (mailing == Mail::Sent && !bug_note.empty()) mailing = Mail::None;       // the next one
    p.y += 104 * S;
    if (keys && pad_used) {
        typed = bug_note;
        p.y += draw_keys(p, in);
        bug_note = typed;
    }
    const Server* to = report_target();
    const bool making = mailing == Mail::Packing || mailing == Mail::Sending;
    const char* send = to ? "Send" : "Save as file";
    const float sw = button_width(send), lw = button_width("Open logs");
    if (button("send", p, ImVec2(sw, bh), send, Kind::Primary, !making && !locked())) {
        mailing = Mail::Packing;
        report_error.clear();
        mail_to = to ? to->base : "";
        job = Job::Report;
        work_error.clear();
        worker = std::thread([this, text = bug_note, to = mail_to] {
            std::wstring zip;
            work_error = make_bug_report(dir.wstring(), text, &zip, to);
            report_file = zip;
            work_done = true;
        });
    }
    put("send", "logs");
    const std::string say = mailing == Mail::Packing || mailing == Mail::Sending ? to ? "Sending" : "Saving" : mailing == Mail::Sent ? "Sent" : to ? to->address : "";
    text(p + ImVec2(sw + 12 * S, (bh - measure(say, 14).y) / 2), cut(say, 14, in - sw - lw - 24 * S), 14, mailing == Mail::Sent ? C.good : C.dim);
    if (button("logs", p + ImVec2(in - lw, 0), ImVec2(lw, bh), "Open logs", Kind::Quiet)) plat::open(dir / "logs");
    focus_on("logs");
    if (ImGui::IsItemFocused()) { at_column = 1; at_row = 1; }
    p.y += bh;
    if (!report_error.empty()) p.y += 10 * S + text(p + ImVec2(0, 10 * S), report_error, 14, C.error, Font::Regular, in).y;
    card = p.y + pad - top;

    auto line = [&](const char* id, const std::string& label, const char* what, bool on) {
        const float bw = button_width(what);
        const bool hit = button(id, c.next(label) - ImVec2(bw, bh / 2), ImVec2(bw, bh), what, Kind::Quiet, on);
        put(id);
        return hit;
    };
    const bool site = !web.empty() || !base.empty();
    c.open(ImVec2(left.x, top + card + 24 * S), "About", (1 + site) * Cards::kRow * S);
    if (line("news", version.empty() ? "Version" : "Version " + version, "What's new", !history.empty())) { past = true; go(Page::News, "back"); }
    if (site && line("site", "Website", "Open", true)) SDL_OpenURL((web.empty() ? base : web).c_str());
    const bool last = g.NavId == ImGui::GetItemID();
    columns_end();

    const float bottom = c.p.y;
    c.open(two ? left + ImVec2(c.w + gap, 0) : ImVec2(left.x, bottom + 24 * S), "Keyboard", kKeys.size() * Cards::kRow * S);
    for (size_t i = 0; i < kKeys.size(); i++) {
        const Keys& k = kKeys[i];
        const ImVec2 r = c.next(i == kShapes ? "" : k.what);
        if (i == kShapes) {
            ImVec2 m(r.x - in + 6 * S, r.y);
            const float h = 5 * S, t = 1.3f * S;
            dl->AddLine(m - ImVec2(h, h), m + ImVec2(h, h), C.text, t);
            dl->AddLine(m + ImVec2(-h, h), m + ImVec2(h, -h), C.text, t);
            m.x += 20 * S;
            dl->AddCircle(m, 5.5f * S, C.text, 0, t);
            m.x += 20 * S;
            dl->AddRect(m - ImVec2(h, h), m + ImVec2(h, h), C.text, 0, 0, t);
            m.x += 20 * S;
            dl->AddTriangle(m + ImVec2(0, -h), m + ImVec2(6 * S, h), m + ImVec2(-6 * S, h), C.text, t);
        }
        float x = r.x;
        for (size_t n = k.keys.size(); n-- > 0;) {
            const float kw = std::max(28 * S, measure(k.keys[n], 12).x + 16 * S), kh = 26 * S;
            x -= kw;
            const ImVec2 a(x, r.y - kh / 2), m = a + ImVec2(kw, kh) / 2;
            dl->AddRect(a, a + ImVec2(kw, kh), C.edge, 4 * S, 0, S);
            if (i == kArrows) {
                const ImVec2 d = n == 0 ? ImVec2(-1, 0) : n == 1 ? ImVec2(0, -1) : n == 2 ? ImVec2(0, 1) : ImVec2(1, 0), side(d.y, d.x), tip = m + d * (4 * S);
                dl->AddLine(m - d * (4 * S), tip, C.text, 1.2f * S);
                dl->AddLine(tip, tip - d * (3 * S) + side * (3 * S), C.text, 1.2f * S);
                dl->AddLine(tip, tip - d * (3 * S) - side * (3 * S), C.text, 1.2f * S);
            } else text(m - measure(k.keys[n], 12) / 2, k.keys[n], 12, C.text);
            x -= 6 * S;
        }
    }
    // Nothing in the keyboard's card takes the selection: down goes on to it all the same.
    if (last && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown) || ImGui::IsKeyPressed(ImGuiKey_DownArrow)))
        ImGui::SetScrollY(std::min(ImGui::GetScrollY() + 100 * S, ImGui::GetScrollMaxY()));

    ImGui::SetCursorScreenPos(ImVec2(at.x, std::max(bottom, c.p.y) + 28 * S));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
}
