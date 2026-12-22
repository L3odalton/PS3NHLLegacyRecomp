// The game's built-in roster (db/nhlng.db in the disc's cacheboot.big) as a roster save SYS-DATA,
// in NHL Legacy's roster save layout (legacy_roster_layout.h: a game-written roster save with its
// rows removed: tools\nhl15_roster_layout.py <nhl\build ... BLUS315400200\SYS-DATA> legacy_roster_layout.h).
// Not from a mod's exported roster: those can lack the DB's last 4 bytes (the closing checksum),
// which this layout needs (24-25Extras did).
//
// Why (2026-12-08, found on the NHL 14 port): the game adds pack teams / 32 teams / more leagues to
// a roster as it loads a roster SAVE (nhl_roster.cpp, nhl_t32_roster.cpp). With no roster save it
// plays nhlng.db untouched, so a player on their own roster who never saved one saw no pack
// leagues and no 32-team season. The launcher places this save then (installer.cpp
// ensure_stock_roster).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// nhlng_bigs: cacheboot.big files to take nhlng.db from (first that has it). Returns "" or an error.
std::string stock_roster_save(const std::vector<std::filesystem::path>& nhlng_bigs, std::vector<uint8_t>& out);

// [NHL-LC] The autumn year of the season a roster save (a SYS-DATA) is of: that of the last draft
// whose players have a round. (The table of the teams' picks does not tell: community rosters leave
// it at 2015.) A roster saved in the 32-team form is of 2021 at least. 0: not a roster, -1: no year.
int roster_season(const std::filesystem::path& sys_data);
