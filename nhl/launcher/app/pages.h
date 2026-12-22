// The launcher's pages: setting the game up, the installation and the removal (pages.cpp),
// the start page, the sign-in and the way into the game (home.cpp), the graphics
// (graphics.cpp), the music (music.cpp), the mods and the roster (mods.cpp), the settings and
// the help (settings.cpp).
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL_timer.h>

#include "../audio_pack.h"
#include "../installer.h"
#include "child.h"
#include "imgui.h"
#include "package.h"

inline constexpr const char* kIniHead = "; NHL Legacy native settings. Written by the launcher; hand edits are kept.";

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

struct App {
    using path = std::filesystem::path;
    enum class Page { Setup, Browse, Installing, Home, SignIn, News, Remove, Removed };
    enum class Tab { Play, Graphics, Music, Mods, Settings, Help };
    enum class Pick { Iso, GameFolder, Update, Target, Songs, Pack, Mod };

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    Page page = Page::Setup;
    package::Source source;
    path dir;                       // where the game goes, or is
    bool pad = false;               // a controller is connected
    bool pad_used = false;          // the last input came from one
    bool quit = false;
    bool away = false;              // the game runs: no window

    ~App();
    void start(const std::vector<std::string>& args, const path& exe);
    void pad_pressed();
    int game_pid() const { return game_run.pid(); }
    void poll();                    // takes in what threads and helpers have done; every turn of the loop
    void draw(ImVec2 at, ImVec2 size);
    float draw_account(ImVec2 right);   // in the window's bar; returns its width
    // The start page has three areas. The arrows and the D-pad stay in the one they are in and
    // leave it only at its edge, by the rules in navigate(); Tab goes through all of them.
    enum class Area { None, Menu, Page, Bar };
    void focus_on(const char* id);  // after an item: takes the selection if it is to get it
    // A page of boxes in columns: up and down stay in their column, left and right change it.
    // Between begin and end place() is called after every item, in the order it is seen; column
    // -1 is the line above the columns. columns_free: this page has no columns after all.
    void columns_begin();
    void place(const char* id, int column);
    void columns_end();
    void columns_free();
    void zone(Area a);              // what is drawn from here on belongs to a; None ends it
    void navigate();                // after everything is drawn
    ImVec2 drag{ -1, -1 };          // where files are held over the window
    void dropped(const std::vector<path>& what);
    void picked(Pick what, const path& p);
    void picked(Pick what, const std::vector<path>& all);
    void save_theme();
    void installed();               // the setup is through: signing in is its last step
    bool busy() const { return worker.joinable(); }
    uint64_t look_every = 60000;    // a launcher left open asks for its update that often, in ms
    bool look_behind = false;       // also while another window is in front
    bool turning() const { return SDL_GetTicks() < turned + kTurn; }
    bool waiting() const { return busy() || reading || account.on() || season.on() || newer.on() || known.on() || forget.on() || mail.on() || connecting; }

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
    bool repairing = false;         // the setup writes the game files of dir again
    bool menu = true, desktop = false;
    // the work in the background
    enum class Job { Install, Remove, Prepare, Report, Update, Songs, Import, Export, Mods };
    Job job = Job::Install;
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
    std::vector<path> ticked;       // songs, in every folder that was looked at
    std::string focus;              // the item that gets the focus next

    // the start page and the sign-in
    enum class Link { Out, Checking, In, Unreachable, Old };
    enum class Step { Choose, Browser, Code, Server };
    Tab tab = Tab::Play;
    bool enter = false;             // the selection goes from the menu into the page
    bool jumping = false;           // focus is to be taken now, also with the keyboard
    SDL_Texture* photo = nullptr;
    std::string given;              // the server the download came from
    std::string server, web, name;  // as set, its website, the player
    bool online = false;
    Link link = Link::Out;
    Child account, season, newer, connection, game_run, known, forget, mail;
    std::string asked, reply;       // the question the account helper works on, its last line
    std::string season_reply, newer_reply;
    double load = -1;               // of the season; below 0: nothing is loading
    bool season_there = false;      // the server has another season than the one here
    double season_size = 0;         // what of it is still to load, in bytes
    double update_load = -1;        // of the launcher's update, the same way

    bool to_update = false;         // it is to be put in place as soon as nothing else works
    bool update_failed = false;
    bool update_there = false;      // the server has another build; newer_version names it
    bool getting = false;           // the player wants it: the helper loads it
    bool quiet = false;             // this look at it is one of look_again's
    bool in_front = false;          // the window, when look_again last saw it
    uint64_t asked_newer = 0;            // when the last look at it began
    std::string version, newer_version;
    struct Release { std::string version, date; std::vector<std::string> items; };
    std::vector<Release> news;      // since the version that is installed
    std::vector<Release> history;   // the versions up to it
    bool past = false;              // the page What's new shows these
    Area area = Area::None;         // where the selection was when this frame began
    std::vector<std::vector<std::string>> columns;  // the ids; of this frame
    std::vector<std::string> header;                // the line above them
    int at_column = -2, at_row = -1;                // -1: in the header, -2: elsewhere
    bool columns_on = false;
    bool stepped_back = false;      // B has been dealt with in this frame
    bool steered = false;           // columns_end has dealt with this frame's direction
    bool zoned = false, had_popup = false;
    int year = 0;                   // the season on this computer, 0: none
    bool want_play = false, connecting = false, crashed = false, retry = false, to_sign = false, first_run = false;
    std::string problem;            // on the start page
    std::string run;                // the names of this game's logs
    path report_file;
    Step step = Step::Choose;
    std::string sign_error, typed;
    bool keys = false;              // the keyboard for the controller is open

    std::map<std::string, std::string> video;       // [video] of nhl_settings.ini
    void load_video();
    void set_video(const std::vector<std::pair<const char*, const char*>>& values);
    void draw_graphics(ImVec2 at, ImVec2 size);

    // the page Music
    enum class View { Main, List, Name, Delete, Export, Import, Servers, RemoveMod };    // Servers: of Settings, RemoveMod: of Mods
    struct Song { path file; std::string key; };    // key: of its details
    struct Playlist { path folder; std::string name; int songs = 0; };
    View view = View::Main;
    std::vector<Song> trax, songs;                  // songs: of the playlist that is open
    std::vector<Playlist> lists;
    Playlist list;                                  // the open one
    std::string at_list = "new";                    // the row it was opened from
    std::map<std::string, std::pair<std::string, std::string>> details;     // title, artist
    bool reading = false;                           // some are still to be read
    uint64_t frame_start = 0;
    double music_read = -1;                         // when the folders were last read
    int volume = 2;
    std::string music_error, songs_error;           // songs_error: of the work before a game
    bool naming_new = false;
    path add_to, pack;
    AudioPackScan scan;
    std::vector<char> chosen;
    bool with_choices = true;
    std::vector<std::pair<ImVec4, path>> drop_rows;
    path trax_dir() const;
    void read_music();
    void read_songs(const path& folder, bool trax, std::vector<Song>& out);
    void show(View v, const std::string& first = {});
    void leave_view();
    bool locked() const;
    void add_songs(const std::vector<std::pair<path, std::vector<path>>>& what);    // folder, files
    void remove_song(const path& p);
    void name_list();
    void pick_pack(const path& p);
    void import_pack(bool choices);
    void export_pack();
    void music_done();
    path drop_target(ImVec2 p) const;
    void drop(const path& p);       // during the setup
    void draw_music(ImVec2 at, ImVec2 size);

    // the page Mods
    std::vector<ModInfo> mods;                      // the folders: each holds a mod, a roster or both
    bool mods_read = false;
    std::string roster, season_from;                // "": the player's own, kServerRoster, or a mod's name
    std::string doomed, mods_error;                 // doomed: the id of a row, see mods.cpp
    std::vector<std::string> fresh, added;          // the ids of what was just added; added: names, while it works
    bool server_there = false, fewer_teams = false;
    int server_year = 0, own_year = 0;              // own_year: of the player's own roster
    void read_mods();
    int roster_year() const;
    void choose_roster(const std::string& r);
    void remove_row();
    void save_order();
    void add_mods(const std::vector<path>& what);
    void mods_done();
    void draw_mods(ImVec2 at, ImVec2 size);

    // the pages Settings and Help
    struct Server { std::string address, base, name; };     // base: its URL; name: the player there
    std::vector<Server> servers, looked;                    // looked: while the helper lists them
    std::string base;                                       // of the server that is set
    std::string server_was;                                 // while another one is being added
    bool intro = false, overtime = false, european = false;
    bool removable = false;                                 // the selection is on something X takes away
    Tab shown_tab = Tab::Play;
    static constexpr uint64_t kTurn = 180;                  // ms a page takes to come in
    Tab drawn_tab = Tab::Play;
    View drawn_view = View::Main;
    ImVec2 turn;                                            // where it comes from
    uint64_t turned = 0;                                    // when the last one began
    enum class Mail { None, Packing, Sending, Sent };
    Mail mailing = Mail::None;
    std::string bug_note, report_error, last_server;        // last_server: base of the last game's
    std::string mail_to, mail_reply;                        // mail_to "": the player keeps the file
    void enter_settings();
    void remember_server();
    void look_known();
    void choose_server(const Server& s);
    void forget_server(const Server& s);
    void leave_server();
    const Server* report_target() const;                    // null: not signed in there
    void report_made();
    void mail_done();
    void poll_settings();
    void repair();
    void draw_settings(ImVec2 at, ImVec2 size);
    void draw_servers(ImVec2 at, ImVec2 size);
    void draw_help(ImVec2 at, ImVec2 size);

    void enter_home();
    void jump(const std::string& id) { focus = id; jumping = true; }
    void save(const char* section, const char* key, const std::string& value);
    bool helper(Child& c, const std::vector<std::string>& args, const char* log);
    static std::string words_for(const std::string& code);    // what the player reads for an error
    void ask(const std::string& cmd, const std::vector<std::string>& more = {});
    void answered();
    void look_up();
    void sign(Step s, const std::string& error = {});
    void sign_out();
    void catch_up();                // the launcher's update, then the season
    void look_again();              // the same look at the update from time to time, unseen
    void ask_newer();
    void newer_done();
    void get_update();
    void read_news(bool before);
    void draw_news(ImVec2 at, ImVec2 size);
    void put_update();
    void update_over();
    bool turned_away(const std::string& code, bool playing);
    void look_season();
    void get_season();
    void season_done();
    void play();
    void prepare();
    void prepared();
    void connected(const std::string& l);
    void start_game();
    void game_over(int code);
    void poll_home();
    void draw_photo(ImVec2 at, ImVec2 size);
    void draw_play(ImVec2 at, ImVec2 size);
    void draw_sign(ImVec2 at, ImVec2 size);
    float draw_keys(ImVec2 at, float width);

    void choose(Pick what);
    void open_list(path p, path from = {});     // copies: it changes at
    void close_list();
    void set_dir(const path& p);
    void check_dir();
    void load_update();
    void install();
    void remove();
    void go(Page p, const char* first);

    void draw_setup(ImVec2 at, ImVec2 size);
    void draw_list(ImVec2 at, ImVec2 size);
    void draw_installing(ImVec2 at, ImVec2 size);
    void draw_home(ImVec2 at, ImVec2 size);
    void draw_remove(ImVec2 at, ImVec2 size);
    float row(ImVec2 at, float width, const char* title, const std::vector<std::pair<std::string, ImU32>>& lines, bool ticked,
              const std::vector<struct RowButton>& buttons, bool first = false);
};

// A value of a line lcconnect prints, "" when it is missing.
std::string field_of(const std::string& json, const char* key);

std::string season_name(int year);              // "2026-27"
ImGuiDir pressed_way();                          // the arrow or D-pad direction of this frame; Tab is none

// Opens the system's own dialog; the answer comes back through App::picked.
void system_dialog(SDL_Window* w, App::Pick what, const std::filesystem::path& from);
