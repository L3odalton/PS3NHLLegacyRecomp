/* NHL: friends and game invitations without PSN.
 *
 * On the console "play a friend" is PSN's: the Player Hub lists the PSN
 * friends (sceNpBasicGetFriendListEntryCount / GetFriendPresenceByIndex), the
 * invitation is a PSN message the system delivers (sceNpBasicSendMessageGui,
 * main type INVITE, the game's 8 bytes attached), and the friend accepts it in
 * a system window (sceNpBasicRecvMessageCustom), after which the game loads
 * the attachment (sceNpBasicRecvMessageAttachmentLoad) and joins the game.
 * The toolkit answers all of this as an offline console.
 *
 * Here the self-hosted server the game is redirected to (PS3_NET_REDIRECT)
 * stands in for PSN, over HTTP on port 5077 (Legacy Connected, routes
 * /legacyconnected/np/...): every player logged in there is a friend, and
 * messages go through its post office. The system window is a panel of our
 * own over the game's picture, like the save list (cellSaveData.c).
 *
 * What the game does, read from the 1.01 program:
 *   func_007A0000  friend list: count, then presence by index; state 2
 *                  (in this game) without presence data lists the friend as
 *                  OSDK_PRESENCE_IDLE
 *   func_00868104  invitation: SendMessageGui with main type 3, sub type 1,
 *                  the recipients from the Hub, 8 bytes of data; it waits for
 *                  event 13 (send invitation result, func_008680F0)
 *   func_0079E838  GetMessageEntryCount(6 = bootable invitations)
 *   func_0079E86C  RecvMessageCustom(3, 2, no container)
 *   func_0079F158  on event 14 loads the attachment whose id is at +0x10 of
 *                  the event data (SceNpBasicExtendedAttachmentData)
 *   func_0079EABC  on sysutil 0x0151 (an invitation accepted in the XMB) loads
 *                  attachment 1 and joins: the receiving side on the console,
 *                  so a new invitation gets a small notice and the PS button
 *                  (keyboard: Home) opens the list, as the XMB would
 *   func_00A8FE60  registers func_00A8FFE0 with RegisterContextSensitiveHandler;
 *                  func_00A8F9C8 drains sceNpBasicGetEvent until 0x8002A66A
 * Event numbers and error codes other than 13 and 0x8002A66A are the SDK's
 * as remembered, not confirmed by the game yet.
 *
 * Without PS3_NET_REDIRECT, or with NHL_NPINVITE=0, none of this is registered
 * and the toolkit's offline answers stay. */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ppu_context.h"

#pragma comment(lib, "ws2_32")
#pragma comment(lib, "gdi32")

extern "C" uint8_t* vm_base;
extern "C" void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*));
extern "C" int32_t cellSysutilQueueGuestCallbackArgs(uint32_t opd, const uint64_t args[8]);
extern "C" const char* np_psnr_online_id(void);
extern "C" uint32_t cellPad_menu_buttons(void);
extern "C" volatile int cellPad_guest_mute;                                   /* cellPad.c */
extern "C" const uint32_t* (*rsx_overlay_frame_hook)(uint32_t* w, uint32_t* h, int* corner); /* rsx_d3d12_backend.c */

namespace {

/* ---- guest memory (big-endian) ---------------------------------------- */
uint8_t* gp(uint32_t ea) { return vm_base + ea; }
uint16_t r16(uint32_t ea) { const uint8_t* p = gp(ea); return uint16_t((p[0] << 8) | p[1]); }
uint32_t r32(uint32_t ea) { const uint8_t* p = gp(ea); return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
void w32(uint32_t ea, uint32_t v) { uint8_t* p = gp(ea); p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }
void w64(uint32_t ea, uint64_t v) { w32(ea, uint32_t(v >> 32)); w32(ea + 4, uint32_t(v)); }
std::string rstr(uint32_t ea, size_t max)
{
    if (!ea) return "";
    std::string s;
    for (size_t i = 0; i < max && gp(ea)[i]; i++) s += char(gp(ea)[i]);
    return s;
}

/* ---- SDK values ---------------------------------------------------------- */
constexpr uint32_t ERR_INVALID_ARGUMENT = 0x8002A665u;
constexpr uint32_t ERR_NO_EVENT         = 0x8002A66Au;   /* confirmed: the game's drain loop ends on it */
constexpr uint32_t ERR_BUSY             = 0x8002A66Fu;
constexpr uint32_t ERR_CANCEL           = 0x8002A671u;
constexpr uint32_t ERR_INVALID_DATA_ID  = 0x8002A673u;
constexpr uint32_t ERR_NOT_CONNECTED    = 0x8002A6A0u;   /* any negative value; the game only tests the sign */

constexpr int EV_PRESENCE                = 1;    /* func_00A8F9C8: adds `from` to the game's friend table */
constexpr int EV_END_OF_INITIAL_PRESENCE = 6;    /* func_00A8FFE0 sets its "presence complete" flags */
constexpr int EV_FRIEND_REMOVED          = 10;   /* func_00A8F9C8: clears the friend's table entry */
constexpr int EV_SEND_ATTACHMENT_RESULT  = 7;
constexpr int EV_SEND_MESSAGE_RESULT     = 12;
constexpr int EV_SEND_INVITATION_RESULT  = 13;   /* confirmed: func_008680F0 */
constexpr int EV_RECV_INVITATION_RESULT  = 14;   /* confirmed: func_0079F158 */

constexpr int MAIN_GENERAL = 1, MAIN_INVITE = 3;
constexpr uint32_t INFO_BOOTABLE_INVITATION = 6;

constexpr uint32_t USERINFO_SIZE = 0xD8;   /* SceNpUserInfo: SceNpId, online name, avatar URL */
constexpr uint32_t PRESENCE_SIZE = 0x188;  /* SceNpBasicPresenceDetails */
constexpr uint32_t NPID_SIZE     = 0x24;
constexpr uint32_t ATTACH_FIRST  = 0x100;  /* our attachment ids; the game loads id 1 for a boot invitation */

/* ---- server ---------------------------------------------------------------- */
std::string g_ip, g_me;
constexpr uint16_t kHttpPort = 5077;
constexpr int kTimeoutMs = 2000;
constexpr DWORD kPollMs = 2000;

std::string url_escape(const std::string& s)
{
    static const char hexd[] = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += char(c);
        else { o += '%'; o += hexd[c >> 4]; o += hexd[c & 15]; }
    }
    return o;
}

/* method path [body] to the server; the reply body of a 200, false otherwise */
bool http(const char* method, const std::string& path, const std::string& body, std::string* out)
{
    bool ok = false;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(kHttpPort);
    if (s != INVALID_SOCKET && inet_pton(AF_INET, g_ip.c_str(), &a.sin_addr) == 1) {
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a);
        fd_set wr, ex;
        FD_ZERO(&wr); FD_SET(s, &wr);
        FD_ZERO(&ex); FD_SET(s, &ex);
        timeval tv{ kTimeoutMs / 1000, (kTimeoutMs % 1000) * 1000 };
        if (select(0, nullptr, &wr, &ex, &tv) > 0 && FD_ISSET(s, &wr)) {
            nb = 0;
            ioctlsocket(s, FIONBIO, &nb);
            const DWORD ms = kTimeoutMs;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
            char head[256];
            snprintf(head, sizeof head, " HTTP/1.0\r\nHost: %s\r\nContent-Length: %u\r\n\r\n", g_ip.c_str(), unsigned(body.size()));
            const std::string req = std::string(method) + " " + path + head + body;
            if (send(s, req.data(), int(req.size()), 0) == int(req.size())) {
                std::string resp;
                char buf[4096];
                int n;
                while (resp.size() < 65536 && (n = recv(s, buf, sizeof buf, 0)) > 0) resp.append(buf, n);
                const size_t line = resp.find("\r\n"), hd = resp.find("\r\n\r\n");
                if (resp.compare(0, 5, "HTTP/") == 0 && hd != std::string::npos && resp.find(" 200") < line) {
                    if (out) *out = resp.substr(hd + 4);
                    ok = true;
                }
            }
        }
    }
    if (s != INVALID_SOCKET) closesocket(s);
    return ok;
}

std::string hex(const std::vector<uint8_t>& v)
{
    static const char d[] = "0123456789abcdef";
    std::string o;
    for (uint8_t b : v) { o += d[b >> 4]; o += d[b & 15]; }
    return o;
}

std::vector<uint8_t> unhex(const std::string& s)
{
    std::vector<uint8_t> v;
    for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back(uint8_t(strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
    return v;
}

std::vector<std::string> split(const std::string& s, char c)
{
    std::vector<std::string> out;
    size_t from = 0;
    for (size_t at; (at = s.find(c, from)) != std::string::npos; from = at + 1) out.push_back(s.substr(from, at - from));
    out.push_back(s.substr(from));
    return out;
}

/* ---- state ------------------------------------------------------------------ */
struct Msg {
    uint64_t id = 0;
    std::string from, subject;
    int main = 0, sub = 0;
    std::vector<uint8_t> data;
};
struct Event {
    int32_t event;
    std::string from;
    std::vector<uint8_t> data;
};

std::mutex g_mx;
std::vector<std::string> g_friends;        /* from the last poll */
std::vector<std::string> g_friend_snap;    /* what the game's last count saw */
std::vector<Msg> g_inbox;                  /* from the last poll */
std::vector<uint64_t> g_handled;           /* accepted or declined, gone from the server soon */
std::map<uint32_t, std::vector<uint8_t>> g_attach;
uint32_t g_next_attach = ATTACH_FIRST;
std::deque<Event> g_events;
uint32_t g_handler, g_handler_arg;
std::atomic<bool> g_panel_open{ false };

void post_event(int32_t ev, uint32_t ret, const std::string& from, std::vector<uint8_t> data);
void panel_run(int main_type, bool system);
void toast_show(const std::string& from);
void toast_hide();
std::vector<uint64_t> g_notified;          /* invitations already announced as they came in */
std::map<std::string, ULONGLONG> g_last_toast;   /* sender -> when last announced */
constexpr ULONGLONG kToastAgainMs = 30000; /* one sender inviting again and again: once per 30 s */

void poll_once()
{
    std::string f, in;
    const bool fok = http("GET", "/legacyconnected/np/friends?me=" + url_escape(g_me), "", &f);
    const bool iok = http("GET", "/legacyconnected/np/inbox?me=" + url_escape(g_me), "", &in);
    std::vector<std::string> came, went;
    std::unique_lock<std::mutex> l(g_mx);
    if (fok) {
        std::vector<std::string> names;
        for (auto& line : split(f, '\n')) {
            std::string n = line;
            while (!n.empty() && (n.back() == '\r' || n.back() == ' ')) n.pop_back();
            if (!n.empty()) names.push_back(n.substr(0, 16));
        }
        if (names != g_friends) {
            printf("[npinvite] friends online: %zu\n", names.size());
            auto has = [](const std::vector<std::string>& v, const std::string& s) {
                for (const auto& x : v) if (x == s) return true;
                return false;
            };
            for (const auto& n : names) if (!has(g_friends, n)) came.push_back(n);
            for (const auto& n : g_friends) if (!has(names, n)) went.push_back(n);
            g_friends = names;
        }
    }
    if (iok) {
        std::vector<Msg> msgs;
        for (auto& line : split(in, '\n')) {
            const auto f2 = split(line, '\t');
            if (f2.size() < 6) continue;
            Msg m;
            m.id = strtoull(f2[0].c_str(), nullptr, 10);
            m.from = f2[1].substr(0, 16);
            m.main = atoi(f2[2].c_str());
            m.sub = atoi(f2[3].c_str());
            m.data = unhex(f2[4]);
            m.subject = f2[5];
            bool handled = false;
            for (uint64_t h : g_handled) handled |= (h == m.id);
            if (!handled) msgs.push_back(m);
        }
        if (msgs.size() != g_inbox.size())
            printf("[npinvite] messages waiting: %zu\n", msgs.size());
        g_inbox = msgs;
    }
    /* The console announces an invitation as it comes in with a small notice
     * over whatever the game shows; the player opens the list with the PS
     * button when it suits them (ps_button_watch). */
    std::string announce;
    const ULONGLONG now = GetTickCount64();
    for (const Msg& m : g_inbox) {
        bool seen = false;
        for (uint64_t n : g_notified) seen |= (n == m.id);
        if (seen || m.main != MAIN_INVITE) continue;
        g_notified.push_back(m.id);
        auto last = g_last_toast.find(m.from);
        if (last != g_last_toast.end() && now - last->second < kToastAgainMs) continue;
        g_last_toast[m.from] = now;
        announce = m.from;
    }
    const bool told = g_handler != 0;   /* before registration, register_handler reports them all */
    l.unlock();
    if (!announce.empty() && !g_panel_open) {
        printf("[npinvite] invitation from %s: notice shown\n", announce.c_str());
        toast_show(announce);
    }
    if (!told) return;
    /* the console reports a friend coming online or leaving as it happens */
    for (const auto& n : came) { printf("[npinvite] %s is online\n", n.c_str()); post_event(EV_PRESENCE, 0, n, {}); }
    for (const auto& n : went) { printf("[npinvite] %s left\n", n.c_str()); post_event(EV_FRIEND_REMOVED, 0, n, {}); }
}

/* The PS button (keyboard: Home) opens the invitation list as the system
 * window, like the console's XMB; pressed again it closes it (panel_run). */
void ps_button_watch()
{
    uint32_t prev = 0;
    for (;;) {
        Sleep(30);
        const uint32_t b = cellPad_menu_buttons();
        if ((b & ~prev & 16) && !g_panel_open.exchange(true)) {
            printf("[npinvite] PS button: invitation list opened\n");
            toast_hide();
            std::thread(panel_run, MAIN_INVITE, true).detach();
        }
        prev = b;
    }
}

void start_poller()
{
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            for (;;) { poll_once(); Sleep(kPollMs); }
        }).detach();
        std::thread(ps_button_watch).detach();
    });
}

/* Hands an event to the game: kept for sceNpBasicGetEvent, then the
 * registered handler is called from the next cellSysutilCheckCallback. */
void post_event(int32_t ev, uint32_t ret, const std::string& from, std::vector<uint8_t> data)
{
    uint32_t h, arg;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_events.size() >= 16) g_events.pop_front();   /* a game that never drains */
        g_events.push_back(Event{ ev, from, std::move(data) });
        h = g_handler; arg = g_handler_arg;
    }
    printf("[npinvite] event %d (result 0x%08X)%s\n", ev, ret, h ? "" : " - no handler registered");
    if (!h) return;
    const uint64_t a[8] = { uint64_t(uint32_t(ev)), ret, 0, arg, 0, 0, 0, 0 };
    cellSysutilQueueGuestCallbackArgs(h, a);
}

void write_user(uint32_t ea, const std::string& name)
{
    if (!ea) return;
    memset(gp(ea), 0, USERINFO_SIZE);
    memcpy(gp(ea), name.data(), std::min<size_t>(name.size(), 16));          /* userId.handle */
    memcpy(gp(ea + NPID_SIZE), name.data(), std::min<size_t>(name.size(), 48)); /* name */
}

/* ---- what is drawn over the game ------------------------------------------- */
/* Two GDI canvases the renderer copies over the game's finished frame
 * (rsx_overlay_frame_hook): the invitation list, a 960x540 system window, and
 * the notice of an invitation that just came in, small in the top right
 * corner, as the console shows it. The list wins while it is open. */
struct Canvas {
    int w, h;
    HDC dc;
    uint32_t* bits;
    std::vector<uint32_t> out[2];
    int flip;
};
constexpr int PW = 960, PH = 540;   /* the list */
constexpr int TW = 400, TH = 74;    /* the notice */
constexpr ULONGLONG kToastMs = 6000;
Canvas g_panel{ PW, PH }, g_toast{ TW, TH };
std::mutex g_gdi;                   /* the poller draws the notice, the list has its own thread */
HFONT g_big, g_mid, g_small, g_tiny;
const uint32_t* volatile g_frame;        /* the list, nullptr = closed */
const uint32_t* volatile g_toast_frame;
std::atomic<ULONGLONG> g_toast_until{ 0 };

const uint32_t* overlay_frame(uint32_t* w, uint32_t* h, int* corner)
{
    if (const uint32_t* f = g_frame) { *w = PW; *h = PH; return f; }
    const uint32_t* t = g_toast_frame;
    if (t && GetTickCount64() < g_toast_until) { *w = TW; *h = TH; *corner = 1; return t; }
    return nullptr;
}

bool canvas_init(Canvas& c)
{
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = c.w;
    bi.bmiHeader.biHeight = -c.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&c.bits), nullptr, 0) : nullptr;
    if (!bmp) return false;
    SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    c.out[0].resize(size_t(c.w) * size_t(c.h));
    c.out[1].resize(size_t(c.w) * size_t(c.h));
    c.dc = dc;
    return true;
}

/* the caller holds g_gdi */
bool overlay_init()
{
    static int ok = -1;
    if (ok >= 0) return ok != 0;
    auto font = [](int px, int weight) {
        return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    };
    g_big = font(30, FW_SEMIBOLD);
    g_mid = font(22, FW_SEMIBOLD);
    g_small = font(22, FW_NORMAL);
    g_tiny = font(12, FW_BOLD);
    ok = canvas_init(g_panel) && canvas_init(g_toast);
    if (ok) rsx_overlay_frame_hook = overlay_frame;
    return ok != 0;
}

/* GDI's BGRX into the renderer's RGBA, into the canvas's other buffer */
const uint32_t* canvas_publish(Canvas& c)
{
    GdiFlush();
    std::vector<uint32_t>& out = c.out[c.flip ^= 1];
    for (size_t i = 0; i < out.size(); i++) {
        const uint32_t p = c.bits[i];
        out[i] = 0xFF000000u | ((p & 0xFF) << 16) | (p & 0xFF00) | ((p >> 16) & 0xFF);
    }
    return out.data();
}

void rect(HDC dc, int x, int y, int w, int h, COLORREF c)
{
    RECT r{ x, y, x + w, y + h };
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

void text(HDC dc, int x, int y, const std::string& s, HFONT f, COLORREF c)
{
    wchar_t w[256];
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 256);
    SelectObject(dc, f);
    SetTextColor(dc, c);
    TextOutW(dc, x, y, w, n > 0 ? n - 1 : 0);
}

/* A PS3 button the way the game draws its prompts: a light disc with the
 * symbol in it. Returns the x where the label text starts. */
enum class Btn { Cross, Circle, PS };
int pad_button(HDC dc, int x, int y_mid, Btn which)
{
    const int r = 12;
    HBRUSH disc = CreateSolidBrush(RGB(225, 228, 232));
    HGDIOBJ old_brush = SelectObject(dc, disc);
    HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, x, y_mid - r, x + 2 * r + 1, y_mid + r + 1);
    HPEN sym = CreatePen(PS_SOLID, 3, RGB(40, 44, 52));
    SelectObject(dc, sym);
    const int cx = x + r, s = 6;
    if (which == Btn::Cross) {
        MoveToEx(dc, cx - s, y_mid - s, nullptr); LineTo(dc, cx + s, y_mid + s);
        MoveToEx(dc, cx + s, y_mid - s, nullptr); LineTo(dc, cx - s, y_mid + s);
    } else if (which == Btn::Circle) {
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, cx - s - 1, y_mid - s - 1, cx + s + 2, y_mid + s + 2);
    } else {
        RECT tr{ x, y_mid - r, x + 2 * r + 1, y_mid + r + 1 };
        SelectObject(dc, g_tiny);
        SetTextColor(dc, RGB(40, 44, 52));
        DrawTextW(dc, L"PS", 2, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(sym);
    DeleteObject(disc);
    return x + 2 * r + 10;
}

void panel_draw(const std::vector<Msg>& m, int sel)
{
    std::lock_guard<std::mutex> l(g_gdi);
    HDC dc = g_panel.dc;
    const COLORREF fg = RGB(235, 238, 242), dim = RGB(150, 158, 170);
    rect(dc, 0, 0, PW, PH, RGB(16, 20, 28));
    text(dc, 40, 24, "Game invitations", g_big, fg);
    rect(dc, 40, 68, PW - 80, 2, RGB(70, 80, 96));
    if (m.empty()) {
        text(dc, 40, 100, "No invitations.", g_big, fg);
    } else {
        const int rows = 4;
        int first = sel - rows + 1;
        if (first < 0) first = 0;
        for (int i = first; i < int(m.size()) && i < first + rows; i++) {
            const int y = 80 + (i - first) * 100;
            if (i == sel) rect(dc, 40, y, PW - 80, 96, RGB(38, 74, 128));
            text(dc, 60, y + 14, m[size_t(i)].from + " invites you", g_big, fg);
            text(dc, 60, y + 52, m[size_t(i)].subject.empty() ? "NHL Legacy" : m[size_t(i)].subject, g_small, i == sel ? fg : dim);
        }
    }
    const int hint_y = PH - 44, hint_mid = hint_y + 14;
    if (m.empty()) {
        text(dc, pad_button(dc, 40, hint_mid, Btn::Circle), hint_y, "Back", g_small, dim);
    } else {
        text(dc, pad_button(dc, 40, hint_mid, Btn::Cross), hint_y, "Accept", g_small, dim);
        text(dc, pad_button(dc, 200, hint_mid, Btn::Circle), hint_y, "Decline", g_small, dim);
    }
    g_frame = canvas_publish(g_panel);
}

/* "X invites you", for a few seconds; the game goes on underneath */
void toast_show(const std::string& from)
{
    std::lock_guard<std::mutex> l(g_gdi);
    if (!overlay_init()) return;
    HDC dc = g_toast.dc;
    const COLORREF fg = RGB(235, 238, 242), dim = RGB(150, 158, 170);
    rect(dc, 0, 0, TW, TH, RGB(16, 20, 28));
    rect(dc, 0, 0, 4, TH, RGB(38, 110, 200));
    text(dc, 18, 8, from + " invites you to a game", g_mid, fg);
    text(dc, pad_button(dc, 18, 52, Btn::PS), 40, "Invitations", g_small, dim);
    g_toast_frame = canvas_publish(g_toast);
    g_toast_until = GetTickCount64() + kToastMs;
}

void toast_hide() { g_toast_until = 0; }

void mark_done(const Msg& m, const char* how)
{
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_handled.push_back(m.id);
        for (size_t i = 0; i < g_inbox.size(); i++)
            if (g_inbox[i].id == m.id) { g_inbox.erase(g_inbox.begin() + long(i)); break; }
    }
    http("POST", "/legacyconnected/np/done?me=" + url_escape(g_me) + "&id=" + std::to_string(m.id) + "&how=" + how, "", nullptr);
}

extern "C" void cellSysutilQueueEvent(int slot, uint32_t status, uint32_t param);
constexpr uint32_t SYSUTIL_SYSTEM_MENU_OPEN     = 0x0131;
constexpr uint32_t SYSUTIL_SYSTEM_MENU_CLOSE    = 0x0132;
constexpr uint32_t SYSUTIL_NP_INVITATION_SELECTED = 0x0151;   /* func_0079EABC: loads attachment 1, joins */
constexpr uint32_t ATTACH_SELECTED_INVITATION   = 1;          /* SCE_NP_BASIC_SELECTED_INVITATION_DATA */

/* a system event, as the console sends it to every registered sysutil slot */
void sysutil_event(uint32_t status)
{
    for (int slot = 0; slot < 4; slot++) cellSysutilQueueEvent(slot, status, 0);
}

/* A system window over the game, which keeps drawing its frames under it; the
 * game's pad reads see nothing meanwhile. Two uses:
 *   system = false: RecvMessageCustom's list, answered with event 14;
 *   system = true:  the console's XMB list, opened with the PS button,
 *                   answered with sysutil NP_INVITATION_SELECTED and the
 *                   invitation as attachment 1.
 * Cross accepts, circle declines (empty list: back), PS closes it untouched. */
void panel_run(int main_type, bool system)
{
    std::vector<Msg> m;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (const Msg& x : g_inbox)
            if (x.main == main_type) m.push_back(x);
    }
    cellPad_guest_mute = 1;
    if (system) sysutil_event(SYSUTIL_SYSTEM_MENU_OPEN);
    int sel = 0;
    const Msg* chosen = nullptr;
    bool decline = false, ready;
    {
        std::lock_guard<std::mutex> l(g_gdi);
        ready = overlay_init();
    }
    if (ready) {
        panel_draw(m, sel);
        while (cellPad_menu_buttons() & 28) Sleep(16);   /* the press that opened it */
        uint32_t prev = cellPad_menu_buttons();
        for (bool done = false; !done && g_panel_open;) {
            Sleep(16);
            const uint32_t b = cellPad_menu_buttons(), hit = b & ~prev;
            prev = b;
            if ((hit & 1) && sel > 0) { sel--; panel_draw(m, sel); }
            if ((hit & 2) && sel + 1 < int(m.size())) { sel++; panel_draw(m, sel); }
            if ((hit & 4) && !m.empty()) { chosen = &m[size_t(sel)]; done = true; }
            if (hit & 8) { decline = !m.empty(); if (decline) chosen = &m[size_t(sel)]; done = true; }
            if (hit & 16) done = true;
        }
        while (cellPad_menu_buttons() & 28) Sleep(16);   /* or the game's menu sees the press */
        g_frame = nullptr;
    } else if (!m.empty() && !system) {
        chosen = &m[0];   /* no panel possible: take the first */
    }
    cellPad_guest_mute = 0;
    if (system) sysutil_event(SYSUTIL_SYSTEM_MENU_CLOSE);
    const bool aborted = !g_panel_open.exchange(false);

    if (!chosen || decline || aborted) {
        if (chosen && decline) {
            printf("[npinvite] invitation %llu from %s declined\n", (unsigned long long)chosen->id, chosen->from.c_str());
            mark_done(*chosen, "declined");
        }
        if (!system) post_event(EV_RECV_INVITATION_RESULT, ERR_CANCEL, "", {});
        return;
    }
    uint32_t id;
    {
        std::lock_guard<std::mutex> l(g_mx);
        id = system ? ATTACH_SELECTED_INVITATION : g_next_attach++;
        g_attach[id] = chosen->data;
    }
    printf("[npinvite] invitation %llu from %s accepted (attachment %u, %zu bytes)\n",
           (unsigned long long)chosen->id, chosen->from.c_str(), id, chosen->data.size());
    mark_done(*chosen, "accepted");
    if (system) {
        sysutil_event(SYSUTIL_NP_INVITATION_SELECTED);
        return;
    }
    /* SceNpBasicExtendedAttachmentData: flags, msgId, {id, size}, userAction, markedAsUsed */
    std::vector<uint8_t> d(0x20, 0);
    for (int i = 0; i < 8; i++) d[size_t(8 + i)] = uint8_t(chosen->id >> (56 - 8 * i));
    for (int i = 0; i < 4; i++) d[size_t(0x10 + i)] = uint8_t(id >> (24 - 8 * i));
    const uint32_t sz = uint32_t(chosen->data.size());
    for (int i = 0; i < 4; i++) d[size_t(0x14 + i)] = uint8_t(sz >> (24 - 8 * i));
    post_event(EV_RECV_INVITATION_RESULT, 0, chosen->from, d);
}

/* ---- the imports ---------------------------------------------------------- */
void ret(ppu_context* c, uint32_t v) { c->gpr[3] = v; }

/* sceNpBasicGetFriendListEntryCount(u32* count) */
void get_friend_count(ppu_context* c)
{
    start_poller();
    const uint32_t out = uint32_t(c->gpr[3]);
    if (!out) return ret(c, ERR_INVALID_ARGUMENT);
    std::lock_guard<std::mutex> l(g_mx);
    static size_t said = size_t(-1);
    if (g_friends.size() != said) { said = g_friends.size(); printf("[npinvite] GetFriendListEntryCount -> %zu\n", said); }
    g_friend_snap = g_friends;
    w32(out, uint32_t(g_friend_snap.size()));
    ret(c, 0);
}

/* sceNpBasicGetFriendPresenceByIndex(u32 index, SceNpUserInfo* user,
 * SceNpBasicPresenceDetails* pres, u32 options) */
void get_friend_presence(ppu_context* c)
{
    const uint32_t index = uint32_t(c->gpr[3]), user = uint32_t(c->gpr[4]), pres = uint32_t(c->gpr[5]);
    std::string name;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (index >= g_friend_snap.size()) return ret(c, ERR_INVALID_ARGUMENT);
        name = g_friend_snap[index];
    }
    write_user(user, name);
    if (pres) {
        memset(gp(pres), 0, PRESENCE_SIZE);
        memcpy(gp(pres), "NHL Legacy", 10);   /* title */
        w32(pres + 0x180, 0);                 /* data size */
        w32(pres + 0x184, 2);                 /* IN_CONTEXT: online in this game */
    }
    ret(c, 0);
}

/* sceNpBasicSendMessageGui(const SceNpBasicMessageDetails* msg, container) */
void send_message_gui(ppu_context* c)
{
    start_poller();
    const uint32_t msg = uint32_t(c->gpr[3]);
    if (!msg) return ret(c, ERR_INVALID_ARGUMENT);
    const int main = r16(msg + 8), sub = r16(msg + 0xA);
    const uint32_t npids = r32(msg + 0x10), count = r32(msg + 0x14);
    const std::string subject = rstr(r32(msg + 0x18), 128);
    const uint32_t data = r32(msg + 0x20), size = r32(msg + 0x24);
    std::vector<std::string> to;
    for (uint32_t i = 0; i < count && i < 8 && npids; i++) to.push_back(rstr(npids + i * NPID_SIZE, 16));
    std::vector<uint8_t> payload;
    if (data && size && size <= 1024) payload.assign(gp(data), gp(data) + size);
    printf("[npinvite] SendMessageGui type %d/%d to %u recipient(s), %u data bytes, subject \"%s\"\n",
           main, sub, count, size, subject.c_str());
    const int ev = main == MAIN_INVITE ? EV_SEND_INVITATION_RESULT
                 : main == MAIN_GENERAL ? EV_SEND_MESSAGE_RESULT : EV_SEND_ATTACHMENT_RESULT;
    if (to.empty()) {
        /* The Hub always names the friend; a message without one would need
         * the console's recipient picker, which is not built. */
        printf("[npinvite]   no recipient given: not sent\n");
        post_event(ev, ERR_CANCEL, "", {});
        return ret(c, 0);
    }
    std::thread([to, main, sub, payload, subject, ev] {
        bool all = true;
        for (const std::string& r : to) {
            const bool ok = http("POST", "/legacyconnected/np/send?from=" + url_escape(g_me) + "&to=" + url_escape(r) +
                                 "&main=" + std::to_string(main) + "&sub=" + std::to_string(sub),
                                 "data=" + hex(payload) + "\nsubject=" + subject + "\n", nullptr);
            printf("[npinvite]   to %s: %s\n", r.c_str(), ok ? "sent" : "FAILED");
            all &= ok;
        }
        post_event(ev, all ? 0 : ERR_NOT_CONNECTED, "", {});
    }).detach();
    ret(c, 0);
}

/* sceNpBasicGetMessageEntryCount(u32 type, u32* count) */
void get_message_count(ppu_context* c)
{
    start_poller();
    const uint32_t type = uint32_t(c->gpr[3]), out = uint32_t(c->gpr[4]);
    if (!out) return ret(c, ERR_INVALID_ARGUMENT);
    uint32_t n = 0;
    if (type == INFO_BOOTABLE_INVITATION) {
        std::lock_guard<std::mutex> l(g_mx);
        for (const Msg& m : g_inbox) n += m.main == MAIN_INVITE;
    }
    static uint32_t last = 0;
    if (n != last) { printf("[npinvite] GetMessageEntryCount(%u) -> %u\n", type, n); last = n; }
    w32(out, n);
    ret(c, 0);
}

/* sceNpBasicRecvMessageCustom(u16 mainType, u32 recvOptions, container) */
void recv_message_custom(ppu_context* c)
{
    const int main = int(c->gpr[3] & 0xFFFF);
    printf("[npinvite] RecvMessageCustom(type %d, options 0x%X)\n", main, unsigned(c->gpr[4]));
    if (g_panel_open.exchange(true)) return ret(c, ERR_BUSY);
    std::thread(panel_run, main, false).detach();
    ret(c, 0);
}

/* sceNpBasicRecvMessageAttachmentLoad(u32 id, void* buffer, u32* size) */
void attachment_load(ppu_context* c)
{
    const uint32_t id = uint32_t(c->gpr[3]), buf = uint32_t(c->gpr[4]), size = uint32_t(c->gpr[5]);
    std::vector<uint8_t> d;
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_attach.find(id);
        if (it == g_attach.end()) {
            printf("[npinvite] AttachmentLoad(%u): no such attachment\n", id);
            return ret(c, ERR_INVALID_DATA_ID);
        }
        d = it->second;
    }
    const uint32_t room = size ? r32(size) : 0;
    const uint32_t n = std::min<uint32_t>(room, uint32_t(d.size()));
    if (buf && n) memcpy(gp(buf), d.data(), n);
    if (size) w32(size, n);
    uint64_t v = 0;
    for (uint32_t i = 0; i < n && i < 8; i++) v = (v << 8) | d[i];
    printf("[npinvite] AttachmentLoad(%u) -> %u bytes (0x%llx)\n", id, n, (unsigned long long)v);
    ret(c, 0);
}

/* sceNpBasicRegisterContextSensitiveHandler(context, handler, arg) */
void register_handler(ppu_context* c)
{
    start_poller();
    std::vector<std::string> friends;
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_handler = uint32_t(c->gpr[4]);
        g_handler_arg = uint32_t(c->gpr[5]);
        friends = g_friends;
    }
    printf("[npinvite] handler registered (opd 0x%08X), %zu friend(s) online\n", unsigned(c->gpr[4]), friends.size());
    /* the console reports each friend's presence, then the end of it */
    for (const auto& n : friends) post_event(EV_PRESENCE, 0, n, {});
    post_event(EV_END_OF_INITIAL_PRESENCE, 0, "", {});
    ret(c, 0);
}

/* sceNpBasicUnregisterHandler() (func_00A8FE60 'stop') */
void unregister_handler(ppu_context* c)
{
    std::lock_guard<std::mutex> l(g_mx);
    g_handler = g_handler_arg = 0;
    g_events.clear();
    ret(c, 0);
}

/* sceNpBasicGetEvent(s32* event, SceNpUserInfo* from, void* data, u32* size) */
void get_event(ppu_context* c)
{
    const uint32_t ev = uint32_t(c->gpr[3]), from = uint32_t(c->gpr[4]), data = uint32_t(c->gpr[5]), size = uint32_t(c->gpr[6]);
    Event e;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_events.empty()) return ret(c, ERR_NO_EVENT);
        e = g_events.front();
        g_events.pop_front();
    }
    printf("[npinvite] GetEvent -> event %d%s%s\n", e.event, e.from.empty() ? "" : " from ", e.from.c_str());
    if (ev) w32(ev, uint32_t(e.event));
    write_user(from, e.from);
    const uint32_t room = size ? r32(size) : 0;
    const uint32_t n = std::min<uint32_t>(room, uint32_t(e.data.size()));
    if (data && n) memcpy(gp(data), e.data.data(), n);
    if (size) w32(size, n);
    ret(c, 0);
}

/* sceNpBasicAbortGui() */
void abort_gui(ppu_context* c)
{
    g_panel_open = false;
    ret(c, 0);
}

}  // namespace

extern "C" void nhl_npinvite_register(void)
{
    const char* ip = getenv("PS3_NET_REDIRECT");
    const char* off = getenv("NHL_NPINVITE");
    if (!ip || !*ip || (off && *off == '0')) return;
    g_ip = ip;
    g_me = np_psnr_online_id();
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    ps3_hle_register_ctx(0xAFEF640Du, "sceNpBasicGetFriendListEntryCount", get_friend_count);
    ps3_hle_register_ctx(0x32C78A6Au, "sceNpBasicGetFriendPresenceByIndex", get_friend_presence);
    ps3_hle_register_ctx(0x01FBBC9Bu, "sceNpBasicSendMessageGui", send_message_gui);
    ps3_hle_register_ctx(0xECD503DEu, "sceNpBasicGetMessageEntryCount", get_message_count);
    ps3_hle_register_ctx(0x806960ABu, "sceNpBasicRecvMessageCustom", recv_message_custom);
    ps3_hle_register_ctx(0x64A704CCu, "sceNpBasicRecvMessageAttachmentLoad", attachment_load);
    ps3_hle_register_ctx(0x4026EAC5u, "sceNpBasicRegisterContextSensitiveHandler", register_handler);
    ps3_hle_register_ctx(0xACB9EE8Eu, "sceNpBasicUnregisterHandler", unregister_handler);
    ps3_hle_register_ctx(0xE035F7D6u, "sceNpBasicGetEvent", get_event);
    ps3_hle_register_ctx(0x481CE0E8u, "sceNpBasicAbortGui", abort_gui);
    start_poller();   /* the friends are known before the game registers its handler */
    printf("[npinvite] friends and invitations through %s:%u as \"%s\"\n", ip, kHttpPort, g_me.c_str());
}
