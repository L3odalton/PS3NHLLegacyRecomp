// The launcher's window: one bar with the name, the theme switch and the window buttons,
// drawn by us, and the pages below it (pages.cpp).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <deque>
#include <fstream>
#include <mutex>

#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"
#include "imgui_internal.h"
#include "look.h"
#include "pages.h"
#include "plat.h"

namespace {
constexpr float kBar = 48, kWinButton = 46;
struct Answer { App::Pick what; std::vector<std::filesystem::path> files; };
std::mutex g_answers_lock;
std::deque<Answer> g_answers;       // from the system's dialogs, which answer on their own thread
float g_buttons = 0;                // where the bar's buttons start: left of it the bar moves the window

struct Shell {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    App* app = nullptr;
    bool drawing = false;
};

SDL_HitTestResult SDLCALL hit_test(SDL_Window* w, const SDL_Point* p, void*)
{
    int W, H;
    SDL_GetWindowSize(w, &W, &H);
    const int e = (int)(6 * look::S);
    if (!(SDL_GetWindowFlags(w) & SDL_WINDOW_MAXIMIZED)) {
        const bool l = p->x < e, r = p->x >= W - e, t = p->y < e, b = p->y >= H - e;
        if (t) return l ? SDL_HITTEST_RESIZE_TOPLEFT : r ? SDL_HITTEST_RESIZE_TOPRIGHT : SDL_HITTEST_RESIZE_TOP;
        if (b) return l ? SDL_HITTEST_RESIZE_BOTTOMLEFT : r ? SDL_HITTEST_RESIZE_BOTTOMRIGHT : SDL_HITTEST_RESIZE_BOTTOM;
        if (l) return SDL_HITTEST_RESIZE_LEFT;
        if (r) return SDL_HITTEST_RESIZE_RIGHT;
    }
    return p->y < kBar * look::S && p->x < g_buttons ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

void edge(SDL_Window* w)
{
    void* native = SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (native) plat::window_edge(native, look::light);
}

void draw_bar(Shell& s, ImVec2 o, float W)
{
    using namespace look;
    const float h = kBar * S, b = kWinButton * S;
    ImGui::GetWindowDrawList()->AddRectFilled(o, o + ImVec2(W, h), C.bar);
    const std::string name = "NHL Legacy";
    text(o + ImVec2(16 * S, (h - measure(name, 14, Font::Bold).y) / 2), name, 14, IM_COL32_WHITE, Font::Bold);
    float x = o.x + W - 3 * b;
    const bool max = SDL_GetWindowFlags(s.win) & SDL_WINDOW_MAXIMIZED;
    if (title_button("min", ImVec2(x, o.y), ImVec2(b, h), Icon::Minimize, false)) SDL_MinimizeWindow(s.win);
    if (title_button("max", ImVec2(x + b, o.y), ImVec2(b, h), max ? Icon::Restore : Icon::Maximize, false))
        max ? SDL_RestoreWindow(s.win) : SDL_MaximizeWindow(s.win);
    if (title_button("x", ImVec2(x + 2 * b, o.y), ImVec2(b, h), Icon::Close, false)) s.app->quit = true;
    x -= 6 * S;
    if (const float w = s.app->draw_account(ImVec2(x, o.y + h / 2)); w > 0) x -= w + 4 * S;
    x -= 34 * S;
    if (title_button("theme", ImVec2(x, o.y + 7 * S), ImVec2(34 * S, 34 * S), look::light ? Icon::Moon : Icon::Sun, true)) {
        set_theme(!look::light);
        edge(s.win);
        s.app->save_theme();
    }
    s.app->focus_on("theme");
    g_buttons = x - o.x;
}

void frame(Shell& s)
{
    if (s.drawing) return;
    s.drawing = true;
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    look::begin_frame(SDL_GetWindowDisplayScale(s.win));
    ImGui::NewFrame();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    const ImVec2 o = vp->Pos, bar(0, kBar * look::S);
    s.app->draw(o + bar, vp->Size - bar);
    s.app->zone(App::Area::Bar);
    draw_bar(s, o, vp->Size.x);
    s.app->zone(App::Area::None);
    s.app->navigate();
    ImGui::End();
    ImGui::Render();
    const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(look::C.bg);
    SDL_SetRenderDrawColorFloat(s.ren, bg.x, bg.y, bg.z, 1);
    SDL_RenderClear(s.ren);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), s.ren);
    s.drawing = false;
}

// While the game runs the launcher is out of the way, and the controller is the game's alone.
void game_mode(Shell& s, bool on)
{
    if (on) {
        SDL_HideWindow(s.win);
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        return;
    }
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
    SDL_ShowWindow(s.win);
    SDL_RaiseWindow(s.win);
}

// While Windows moves or resizes the window our loop stands still; this keeps drawing.
bool SDLCALL watch(void* p, SDL_Event* e)
{
    Shell& s = *(Shell*)p;
    if (e->type == SDL_EVENT_WINDOW_EXPOSED && SDL_IsMainThread() && !s.drawing) { frame(s); SDL_RenderPresent(s.ren); }
    return true;
}

#ifdef LAUNCHER_TEST
// launcher_test --script <file>: one command per line, run in order.
//   pad <a|b|up|down|left|right>  presses the button       wait <frames>
//   game|update|dir <path>        as if picked             shot <file.bmp>
//   size <w> <h>                  of the window             click <x> <y>, in CSS pixels
//   key <name>                    of the keyboard, SDL's name
//   songs|pack|mod <path>         as if picked             drag <x> <y>, drop <x> <y> <path>
//   mouse <down|move|up> <x> <y>
//   type <text>                   played                    until the game has started and ended
//   first                         as if just installed
//   idle <seconds>                until the work ends      quit
struct Script {
    std::ifstream f;
    int wait = 0;
    SDL_Joystick* pad = nullptr;    // a virtual one: takes the same way as a real controller
    int down = -1;
    std::string shot, again;
    Uint64 until = 0;
    bool played = false, gone = false;
    void attach()
    {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        pad = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
    }
    void step(App& app)
    {
        if (!f.is_open()) return;
        if (wait > 0 && down >= 0) { wait--; return; }
        if (down >= 0) { SDL_SetJoystickVirtualButton(pad, down, false); down = -1; wait = 3; return; }
        if (played) { if (!app.away) { if (gone) { played = gone = false; wait = 5; } } else gone = true; return; }
        if (until) { if (app.waiting() && SDL_GetTicks() < until) return; until = 0; wait = 3; }
        if (wait > 0) { wait--; return; }
        std::string l;
        if (!again.empty()) l.swap(again);
        else if (!std::getline(f, l)) return;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        const size_t sp = l.find(' ');
        const std::string c = l.substr(0, sp), a = sp == std::string::npos ? "" : l.substr(sp + 1);
        if (c == "pad") {
            if (!pad) { wait = 10; attach(); again = l; return; }
            down = SDL_GetGamepadButtonFromString(a == "lb" ? "leftshoulder" : a == "rb" ? "rightshoulder" : a == "a" || a == "b" || a == "x" ? a.c_str() : ("dp" + a).c_str());
            SDL_SetJoystickVirtualButton(pad, down, true);
            wait = 2;
        } else if (c == "key") {
            for (int i = 0; i < 2; i++) {
                SDL_Event e = {};
                e.type = i ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
                e.key.windowID = SDL_GetWindowID(app.window);
                e.key.key = SDL_GetKeyFromName(a.c_str());
                e.key.scancode = SDL_GetScancodeFromName(a.c_str());
                e.key.down = !i;
                SDL_PushEvent(&e);
            }
            wait = 6;
        } else if (c == "wait") wait = atoi(a.c_str());
        else if (c == "game") app.picked(std::filesystem::is_directory(plat::from_utf8(a)) ? App::Pick::GameFolder : App::Pick::Iso, plat::from_utf8(a));
        else if (c == "update") app.picked(App::Pick::Update, plat::from_utf8(a));
        else if (c == "dir") app.picked(App::Pick::Target, plat::from_utf8(a));
        else if (c == "songs" || c == "pack") app.picked(c == "pack" ? App::Pick::Pack : App::Pick::Songs, std::vector<std::filesystem::path>{ plat::from_utf8(a) });
        else if (c == "mod") app.picked(App::Pick::Mod, std::vector<std::filesystem::path>{ plat::from_utf8(a) });
        else if (c == "drag" || c == "drop") {
            float x = 0, y = 0;
            int n = 0;
            sscanf(a.c_str(), "%f %f %n", &x, &y, &n);
            app.drag = ImVec2(x * look::S, y * look::S);
            if (c == "drop") app.dropped({ plat::from_utf8(a.substr(n)) });
        }
        else if (c == "shot") shot = a;
        else if (c == "played") played = true;
        else if (c == "first") app.installed();
        else if (c == "idle") until = SDL_GetTicks() + (Uint64)atoi(a.c_str()) * 1000;
        else if (c == "size") { int w = 0, h = 0; sscanf(a.c_str(), "%d %d", &w, &h); SDL_SetWindowSize(app.window, w, h); wait = 5; }
        else if (c == "click") {
            float x = 0, y = 0;
            sscanf(a.c_str(), "%f %f", &x, &y);
            for (int i = 0; i < 3; i++) {
                SDL_Event e = {};
                e.type = i == 0 ? SDL_EVENT_MOUSE_MOTION : i == 1 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                if (!i) { e.motion.windowID = SDL_GetWindowID(app.window); e.motion.x = x * look::S; e.motion.y = y * look::S; }
                else { e.button.windowID = SDL_GetWindowID(app.window); e.button.button = SDL_BUTTON_LEFT; e.button.down = i == 1; e.button.x = x * look::S; e.button.y = y * look::S; }
                SDL_PushEvent(&e);
            }
            wait = 8;
        } else if (c == "mouse") {              // down, move or up
            char what[8] = {};
            float x = 0, y = 0;
            sscanf(a.c_str(), "%7s %f %f", what, &x, &y);
            SDL_Event e = {};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = SDL_GetWindowID(app.window); e.motion.x = x * look::S; e.motion.y = y * look::S;
            SDL_PushEvent(&e);
            if (what[0] != 'm') {
                e = {};
                e.type = what[0] == 'd' ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.windowID = SDL_GetWindowID(app.window); e.button.button = SDL_BUTTON_LEFT; e.button.down = what[0] == 'd'; e.button.x = x * look::S; e.button.y = y * look::S;
                SDL_PushEvent(&e);
            }
            wait = 6;
        } else if (c == "type") {
            static std::string t;
            t = a;
            SDL_Event e = {};
            e.type = SDL_EVENT_TEXT_INPUT;
            e.text.windowID = SDL_GetWindowID(app.window);
            e.text.text = t.c_str();
            SDL_PushEvent(&e);
            wait = 5;
        } else if (c == "quit") app.quit = true;
    }
} g_script;
#endif
}  // namespace

void system_dialog(SDL_Window* w, App::Pick what, const std::filesystem::path& from)
{
    static const SDL_DialogFileFilter iso[] = { { "PS3 ISO", "iso" }, { "All files", "*" } }, pkg[] = { { "PS3 update", "pkg" }, { "All files", "*" } },
                                      songs[] = { { "Songs", "mp3;m4a;aac;mp4;wav;wma;flac" } }, pack[] = { { "Exported music", "nhlaudio;zip" } },
                                      mod[] = { { "Rosters and mods", "zip;rar;7z" }, { "All files", "*" } };
    static std::string start;       // the dialog reads it after this call has returned
    start = plat::utf8(from);
    auto answer = [](void* what, const char* const* files, int) {
        if (!files || !*files) return;
        Answer a = { (App::Pick)(intptr_t)what, {} };
        for (; *files; files++) a.files.push_back(plat::from_utf8(*files));
        { std::lock_guard<std::mutex> l(g_answers_lock); g_answers.push_back(std::move(a)); }
        SDL_Event e = {};
        e.type = SDL_EVENT_USER;    // wakes the loop
        SDL_PushEvent(&e);
    };
    void* tag = (void*)(intptr_t)what;
    const char* at = start.empty() ? nullptr : start.c_str();
    if (what == App::Pick::Iso) SDL_ShowOpenFileDialog(answer, tag, w, iso, 2, at, false);
    else if (what == App::Pick::Update) SDL_ShowOpenFileDialog(answer, tag, w, pkg, 2, at, false);
    else if (what == App::Pick::Songs) SDL_ShowOpenFileDialog(answer, tag, w, songs, 1, at, true);
    else if (what == App::Pick::Pack) SDL_ShowOpenFileDialog(answer, tag, w, pack, 1, at, false);
    else if (what == App::Pick::Mod) SDL_ShowOpenFileDialog(answer, tag, w, mod, 2, at, true);
    else SDL_ShowOpenFolderDialog(answer, tag, w, at, false);
}

int main(int, char**)
{
    const std::vector<std::string> args = plat::arguments();
    const std::filesystem::path exe = plat::exe_path();
    // Windows' list of apps starts the installed exe, which cannot delete itself: a copy does it.
    if (!args.empty() && args[0] == "--uninstall") {
        std::error_code ec;
        const auto copy = std::filesystem::temp_directory_path(ec) / "Uninstall NHL Legacy.exe";
        std::filesystem::copy_file(exe, copy, std::filesystem::copy_options::overwrite_existing, ec);
        return !ec && plat::start(copy, { "--remove", plat::utf8(exe.parent_path()) }, copy.parent_path()) ? 0 : 1;
    }
    // After an update the old launcher is still on its way out.
    if (!args.empty() && args[0] == "--updated") for (int i = 0; i < 100 && !plat::first(exe); i++) SDL_Delay(100);
    if (!plat::first(exe)) return 0;

#ifdef LAUNCHER_TEST
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");    // a script runs behind other windows too
#else
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
#endif
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NHL Legacy", SDL_GetError(), nullptr);
        return 1;
    }
    const float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    SDL_Rect room = { 0, 0, 1280, 800 };
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room);
    Shell s;
    s.win = SDL_CreateWindow("NHL Legacy", std::min((int)(960 * scale), room.w), std::min((int)(640 * scale), room.h),
                             SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    s.ren = s.win ? SDL_CreateRenderer(s.win, nullptr) : nullptr;
    if (!s.ren) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NHL Legacy", SDL_GetError(), nullptr);
        return 1;
    }
    SDL_SetWindowMinimumSize(s.win, std::min((int)(720 * scale), room.w), std::min((int)(560 * scale), room.h));
    SDL_SetWindowHitTest(s.win, hit_test, nullptr);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigDebugHighlightIdConflicts = false;
    io.ConfigNavEscapeClearFocusItem = false;   // B goes back to the menu, the selection stays
    ImGui::GetCurrentContext()->ConfigNavWindowingKeyNext = ImGui::GetCurrentContext()->ConfigNavWindowingKeyPrev = 0;
    ImGui_ImplSDL3_InitForSDLRenderer(s.win, s.ren);
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);     // whichever the player picks up
    ImGui_ImplSDLRenderer3_Init(s.ren);
    look::load_fonts();
    look::set_theme(SDL_GetSystemTheme() == SDL_SYSTEM_THEME_LIGHT);

    {
        App app;
        s.app = &app;
        app.window = s.win;
        app.renderer = s.ren;
        app.start(args, exe);
#ifdef LAUNCHER_TEST
        app.look_every = 4000;
        app.look_behind = true;     // a script runs behind other windows
        if (const char* f = SDL_getenv("LAUNCHER_SCRIPT")) g_script.f.open(plat::from_utf8(f));     // for the one an update starts
        for (size_t i = 0; i + 1 < args.size(); i++) if (args[i] == "--script") { g_script.f.close(); g_script.f.open(plat::from_utf8(args[i + 1])); }
#endif
        SDL_AddEventWatch(watch, &s);
        edge(s.win);
        SDL_ShowWindow(s.win);
        bool away = false;
        std::vector<std::filesystem::path> dropped;
        int awake = 10;             // frames to draw before the loop may sleep again
        while (!app.quit) {
            SDL_Event e;
            bool got = awake > 0 ? SDL_PollEvent(&e) : SDL_WaitEventTimeout(&e, app.waiting() ? 33 : 100);
            for (; got; got = SDL_PollEvent(&e)) {
                awake = 10;
                ImGui_ImplSDL3_ProcessEvent(&e);
                switch (e.type) {
                case SDL_EVENT_QUIT:
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED: app.quit = true; break;
                case SDL_EVENT_DROP_POSITION: app.drag = ImVec2(e.drop.x, e.drop.y); break;
                case SDL_EVENT_DROP_FILE: dropped.push_back(plat::from_utf8(e.drop.data)); break;
                case SDL_EVENT_DROP_COMPLETE: app.dropped(dropped); dropped.clear(); break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN: app.pad_pressed(); break;
                case SDL_EVENT_GAMEPAD_AXIS_MOTION: if (abs(e.gaxis.value) > 16000) app.pad_pressed(); break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_KEY_DOWN: app.pad_used = false; break;
                }
            }
            if (awake > 0) awake--;
            if (app.turning()) awake = std::max(awake, 2);
#ifdef LAUNCHER_TEST
            awake = 10;
            g_script.step(app);
#endif
            { int n = 0; SDL_free(SDL_GetGamepads(&n)); app.pad = n > 0; }
            for (;;) {
                Answer a;
                { std::lock_guard<std::mutex> l(g_answers_lock); if (g_answers.empty()) break; a = g_answers.front(); g_answers.pop_front(); }
                app.picked(a.what, a.files);
            }
            app.poll();
            if (plat::knocked()) {
                if (app.away) plat::raise(app.game_pid());
                else { SDL_RestoreWindow(s.win); SDL_RaiseWindow(s.win); }
            }
            if (app.away != away) game_mode(s, away = app.away);
            if (away || SDL_GetWindowFlags(s.win) & SDL_WINDOW_MINIMIZED) { SDL_Delay(50); continue; }
            frame(s);
#ifdef LAUNCHER_TEST
            if (!g_script.shot.empty()) {
                if (SDL_Surface* p = SDL_RenderReadPixels(s.ren, nullptr)) { SDL_SaveBMP(p, g_script.shot.c_str()); SDL_DestroySurface(p); }
                g_script.shot.clear();
            }
#endif
            SDL_RenderPresent(s.ren);
        }
        SDL_RemoveEventWatch(watch, &s);
        SDL_HideWindow(s.win);
    }
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(s.ren);
    SDL_DestroyWindow(s.win);
    SDL_Quit();
    return 0;
}
