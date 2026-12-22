// "Report a problem": one zip with what a player can send back after a crash,
// freeze or graphics glitch -- their description, PC info, settings, the last
// game sessions' logs and that session's F9 frame captures.
#pragma once
#include <string>

// Writes <install>\logs\bug_report_<date>_<time>.zip. Returns "" on success
// (path in *zip_out), else what went wrong.
// server: the report goes to that server. Then only the games played on it are in it, and the
// settings without the names of other servers; offline games are in when the last one was offline.
std::string make_bug_report(const std::wstring& install_dir, const std::string& note, std::wstring* zip_out,
                            const std::string& server = "");

// The server of the last game, as the launcher wrote it into that game's log ("server: ...");
// "" when it was offline or is not known.
std::string last_game_server(const std::wstring& install_dir);
