// The launcher's pages. So far: setting the game up, the installation, the start page
// (still opens the old launcher) and the removal.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../installer.h"
#include "imgui.h"
#include "package.h"

struct SDL_Window;

struct App {
    using path = std::filesystem::path;
    enum class Page { Setup, Browse, Installing, Home, Remove, Removed };
    enum class Pick { Iso, GameFolder, Update, Target };

    SDL_Window* window = nullptr;
    Page page = Page::Setup;
    package::Source source;
    path dir;                       // where the game goes, or is
    bool pad = false;               // a controller is connected
    bool pad_used = false;          // the last input came from one
    bool quit = false;

    ~App();
    void start(const std::vector<std::string>& args, const path& exe);
    void draw(ImVec2 at, ImVec2 size);
    void drop(const path& p);       // a file or folder dropped on the window
    void picked(Pick what, const path& p);
    void save_theme();
    bool busy() const { return worker.joinable(); }

private:
    struct Choice { path src; std::string found, error; };
    Choice game, update;
    // the download from Sony
    std::thread loader;
    std::atomic<bool> load_cancel{ false }, load_done{ false };
    std::atomic<double> load_frac{ 0 };
    std::string load_error;
    // the folder
    bool dir_used = false;          // a complete installation is there
    std::string dir_error, dir_note;
    bool menu = true, desktop = false;
    // the installation
    std::thread worker;
    InstallProgress progress;
    std::atomic<double> program_frac{ 0 };
    std::atomic<bool> work_done{ false };
    std::string work_error;
    bool keep = true;               // removal: leave the player's own files
    // the file list for the controller
    struct Entry { path p; std::string name; bool folder; };
    Pick pick = Pick::Iso;
    path at;                        // empty: the drives
    std::vector<Entry> entries;
    std::string list_error;
    std::string focus;              // the item that gets the focus next

    void choose(Pick what);
    void open_list(const path& p, const path& from = {});
    void close_list();
    void set_dir(const path& p);
    void check_dir();
    void load_update();
    void install();
    void remove();
    void done();
    void focus_on(const char* id);
    void go(Page p, const char* first);

    void draw_setup(ImVec2 at, ImVec2 size);
    void draw_list(ImVec2 at, ImVec2 size);
    void draw_installing(ImVec2 at, ImVec2 size);
    void draw_home(ImVec2 at, ImVec2 size);
    void draw_remove(ImVec2 at, ImVec2 size);
    float row(ImVec2 at, float width, const char* title, const std::vector<std::pair<std::string, ImU32>>& lines, bool ticked,
              const std::vector<struct RowButton>& buttons, bool first = false);
};

// Opens the system's own dialog; the answer comes back through App::picked.
void system_dialog(SDL_Window* w, App::Pick what, const std::filesystem::path& from);
