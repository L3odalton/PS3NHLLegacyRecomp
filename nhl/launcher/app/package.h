// The program's own files: where they come from, how they get into the player's folder and
// how they leave it again.
//
// The download is one exe: the launcher with the package (a zip of the program files)
// behind it, then "LCPACK01" and the package's length (8 bytes, little endian). See
// tools/pack_launcher.py. A server that hands it out puts its address behind that, then
// "LCADDR01" and the address's length, so that nobody types it. The installed launcher carries no package.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace package {
namespace fs = std::filesystem;
constexpr const char* kLauncher = "Launcher.exe";

struct Source {
    fs::path exe;              // the running launcher
    uint64_t exe_size = 0;     // without the package
    uint64_t zip_size = 0;     // 0: the program files lie in folder instead
    fs::path folder;
    std::string server;        // the one the download came from
    bool ok() const { return zip_size || !folder.empty(); }
};
// folder overrides the search (the test build).
Source find(const fs::path& exe, const fs::path& folder = {});

// Copies the program into dir and lists the files in dir\program_files.txt. "" or an error.
std::string install(const Source& s, const fs::path& dir, std::atomic<double>& frac, const std::atomic<bool>& cancel);

// The build dir holds, from its version.txt: the server compares the id, people read the
// version. Both are empty for a program that was put there by hand.
struct Build { std::string version, id; };
Build installed(const fs::path& dir);

// Puts the program of a newer download (s) in the place of the one in dir. It is unpacked
// whole before the first file moves, and an error puts every file back. What the player has
// there stays, and so does what does not belong to the program. "" or an error.
std::string update(const Source& s, const fs::path& dir, std::atomic<double>& frac, const std::atomic<bool>& cancel);

// Removes the program and the game from dir; keep leaves saves, music, mods and settings.
// Files this app did not put there stay. "" or an error.
std::string uninstall(const fs::path& dir, bool keep);

uint64_t folder_size(const fs::path& dir);
}  // namespace package
