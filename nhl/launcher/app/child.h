// A program running beside the launcher: the connection helper with its subcommands, and
// the game. SDL starts it, so this is the same on every system. Nothing here blocks: the
// window's loop asks for lines and for the end.
#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

struct SDL_Process;

class Child {
public:
    struct Setup {
        std::filesystem::path exe;
        std::vector<std::string> args;
        std::filesystem::path dir;                                // its working folder
        std::filesystem::path out, err;                           // files its output goes to; empty: nowhere
        std::vector<std::pair<std::string, std::string>> env;     // on top of our own
        bool talk = false;                                        // its lines come to us, and stop() ends it
    };
    ~Child() { stop(); }
    bool start(const Setup& s);
    bool on() const { return p != nullptr; }
    bool line(std::string& l);          // the next line, when there is one
    bool ended(int& code);              // true once, when it is over and every line was read
    int pid() const;
    void stop();                        // closes its input, which ends a helper; a game goes on alone

private:
    SDL_Process* p = nullptr;
    bool talk = false, eof = false;
    std::string text;
};
