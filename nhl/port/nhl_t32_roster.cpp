/* [NHL local patch #330] The 32-team season switch: the player's own roster made into a
 * 32-team roster for the chosen season (2021-22 .. 2026-27) as the game loads it.
 *
 * The roster file is not touched: cellSaveData's roster hook (nhl_roster.cpp) hands the game
 * the converted copy; the game writes it back only when it saves the roster. A roster that is
 * already a 32-team one (player rights of 6 bits: Puck Peak's, or one saved here) is not
 * changed again.
 *
 * What a converted roster holds (Puck Peak's gamepatch.py roster rules, github.com/MatusRiedl/
 * nhl-legacy-pc-online-blueline, MIT, made for any roster that keeps Seattle / Vegas in the
 * All-Star slots 30 / 31 and Coachella Valley / Henderson in custom slots):
 *  - farm clubs: Coachella Valley and Henderson are found by name in the custom slots
 *    222-251 (each roster family keeps them elsewhere); the 32-team code takes those slots
 *    (nhl_t32_farm, read by the farm list in nhl_t32_funcs.cpp), they join the AHL Pacific;
 *    the AHL clubs 32-61 go into Puck Peak's divisions (the code fills them by slot).
 *  - rights 6 bits (Vegas = 32); Seattle's / Vegas's players hold their team's rights; every
 *    farm club holds at least 6 F / 2 D / 1 G of its NHL team's players (free players of
 *    the club sign a two-way deal, youngest first).
 *  - NHL divisions of 2021-27 (Arizona / Utah Central, Seattle / Vegas Pacific); All-Star
 *    teams in EASHL 1 / 2 (220 / 221) with the All-Star art and rink.
 *  - the season's real calendar (nhlschedule + favoriteteamschedule) with the All-Star
 *    game, the next seasons' template a week later (nhlfutureschedule), and the season's real
 *    AHL calendar (ahlschedule, clubs by the game's native slot table).
 *  - years: the game shows its own 2015 as the season's year (nhl_t32_k); birth years move
 *    with it from the roster's own year (found from the draft ages), the teams' draft picks k
 *    later (Puck Peak's year_shift).
 *  - money: the patch plays the season's real salary cap (nhl_t32_cap); a roster's money is
 *    scaled to the stock $71.4M cap of its own year, so it is scaled back to real dollars.
 */
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "nhl_t32_sched.inc"

extern "C" int nhl_t32_on;
extern "C" int nhl_t32_k, nhl_t32_own_k;   /* the league on screen; the player's own files */
/* The roster's Coachella Valley / Henderson slots (farm keys 62 / 63); Puck Peak's 234 / 235. */
extern "C" int nhl_t32_farm[2] = { 234, 235 };

typedef unsigned (*nhl_db_depth_fn)(const char table[4], const char field[4], unsigned bits, void* user);
int nhlr_unpack(const uint8_t* f, size_t n, std::vector<uint8_t>& db, uint32_t& dbsize);
int nhlr_resize(std::vector<uint8_t>& db, uint32_t& dbsize, const char name[4], unsigned cap, uint8_t fill);
int nhlr_widen(std::vector<uint8_t>& db, uint32_t dbsize, nhl_db_depth_fn depth, void* user, int* widened);
int nhlr_pack(const uint8_t* f, std::vector<uint8_t>& db, uint32_t dbsize, uint8_t** out, size_t* out_n);
extern "C" const char* nhl_roster_last_error;
/* [NHL-LC] The All-Star teams' own art ids. Two digits like 30 / 31 (the names inside a rendering file are
 * renamed in place), and without team art in the game's archives (no jersey, logo, banner, centre ice). */
extern "C" const int nhl_t32_star_art[2] = { 62, 63 };   /* nhl_t32_boot makes them aliases of 30 / 31 */
static const int* const kStarArt = nhl_t32_star_art;

namespace t32r {

inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
inline uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
inline void put_be16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* ---- salary cap by season (Puck Peak CAP_TABLE for 2026-29; the CBA's for 2021-26) ---- */
struct Cap { int year; unsigned floor, cap, lowest, rookie; };
const Cap kCaps[] = {
    { 2021, 61000000u,  81500000u,  750000u,  925000u },
    { 2022, 61000000u,  82500000u,  750000u,  950000u },
    { 2023, 61700000u,  83500000u,  775000u,  950000u },
    { 2024, 65000000u,  88000000u,  775000u,  950000u },
    { 2025, 70600000u,  95500000u,  775000u,  975000u },
    { 2026, 76900000u, 104000000u,  850000u, 1025000u },
    { 2027, 83900000u, 113500000u,  900000u, 1075000u },
    { 2028, 94350000u, 127500000u,  950000u, 1125000u },
    { 2029, 94350000u, 127500000u, 1000000u, 1175000u },
};
/* [NHL-LC] The season a mod brings (USRDIR/season/season.txt, t32_season_file below); year 0 = none. It goes
 * before the built-in tables, so a new season needs no new build. */
struct FileSeason { int year = 0; std::vector<uint32_t> nhl, ahl; std::vector<Cap> caps; T32Season nhl_season{}, ahl_season{}; };
FileSeason g_file;

const Cap& cap_of(int year)
{
    if (!g_file.caps.empty() && year >= g_file.caps[0].year)      /* a roster's own, earlier year: the table below */
        return g_file.caps[std::min(year - g_file.caps[0].year, (int)g_file.caps.size() - 1)];
    const int n = (int)(sizeof kCaps / sizeof kCaps[0]);
    return kCaps[std::min(std::max(year - kCaps[0].year, 0), n - 1)];
}
const double kGameCap = 71400000.0;     /* the stock game's cap: rosters scale their money to it */

/* ---- dates ---- */
int days_from_civil(int y, int m, int d)   /* m 1-12, d 1-31 */
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe - 719468;
}
void civil_from_days(int z, int& y, int& m, int& d)
{
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    y = (int)yoe + era * 400 + (m <= 2);
}

/* ---- a table of an unpacked DB ---- */
struct F { uint32_t type = 0, off = 0, bits = 0; };
struct Tab {
    std::vector<uint8_t>* db = nullptr;
    uint32_t h = 0;
    bool open(std::vector<uint8_t>& d, const char* tag)
    {
        db = &d;
        const uint32_t ntab = be32(&d[0x10]), base = 0x18 + ntab * 8;
        for (uint32_t t = 0; t < ntab; t++)
            if (memcmp(&d[0x18 + t * 8], tag, 4) == 0) { h = base + be32(&d[0x18 + t * 8 + 4]); return true; }
        return false;
    }
    uint32_t recb() const { return be32(&(*db)[h + 8]); }
    uint32_t cap() const { return be16(&(*db)[h + 0x14]); }
    uint32_t cnt() const { return be16(&(*db)[h + 0x16]); }
    void set_cnt(uint32_t n) { put_be16(&(*db)[h + 0x16], n); }
    uint32_t nf() const { return (*db)[h + 0x1C]; }
    uint8_t* row(uint32_t r) { return &(*db)[h + 0x28 + nf() * 16 + (size_t)r * recb()]; }
    F f(const char* name) const
    {
        for (uint32_t k = 0; k < nf(); k++) {
            const uint8_t* d = &(*db)[h + 0x28 + k * 16];
            if (memcmp(d + 8, name, 4) == 0) return F{ be32(d), be32(d + 4), be32(d + 12) };
        }
        return F{};
    }
    uint64_t get(uint32_t r, F f)
    {
        const uint8_t* p = row(r);
        uint64_t v = 0;
        for (uint32_t i = 0; i < f.bits; i++) { const uint32_t b = f.off + i; v = v << 1 | ((p[b >> 3] >> (7 - (b & 7))) & 1); }
        return v;
    }
    void set(uint32_t r, F f, uint64_t v)
    {
        uint8_t* p = row(r);
        for (uint32_t i = 0; i < f.bits; i++) {
            const uint32_t b = f.off + f.bits - 1 - i;
            const uint8_t m = (uint8_t)(0x80 >> (b & 7));
            if ((v >> i) & 1) p[b >> 3] |= m; else p[b >> 3] &= (uint8_t)~m;
        }
    }
    uint64_t mask(F f) const { return f.bits >= 64 ? ~0ull : (1ull << f.bits) - 1; }
    std::string str(uint32_t r, F f)
    {
        const char* p = (const char*)row(r) + f.off / 8;
        return std::string(p, strnlen(p, f.bits / 8));
    }
    void set_str(uint32_t r, F f, const char* s)
    {
        uint8_t* p = row(r) + f.off / 8;
        const size_t n = f.bits / 8;
        memset(p, 0, n);
        memcpy(p, s, std::min(strlen(s), n - 1));
    }
};

/* ---- calendars ---- */
struct Row { int m, d, home, away; };   /* month 0 = January, day 0-based */

const T32Season* season_of(int year)
{
    if (g_file.year == year) return &g_file.nhl_season;
    for (const T32Season& s : kT32Seasons) if (s.year == year) return &s;
    return nullptr;
}

/* The AHL season of a year; nullptr = none, ahl_rows makes one up. */
const T32Season* ahl_season_of(int year)
{
    if (g_file.year == year) return g_file.ahl.empty() ? nullptr : &g_file.ahl_season;
    for (const T32Season& s : kT32AhlSeasons) if (s.year == year) return &s;
    return nullptr;
}

/* The season's real games and the All-Star row (a team against itself, Puck Peak's ALL_PATCH): in the
 * middle of the longest run of days without games between 20 January and 20 February, the lowest
 * slot that has no game that day. */
bool season_rows(int year, std::vector<Row>& out, int& star_team, int& star_day)
{
    const T32Season* s = season_of(year);
    if (!s) return false;
    std::vector<std::pair<int, Row>> rows;
    std::vector<char> busy_day(400, 0);
    const int day0 = days_from_civil(year, 7, 1);
    for (unsigned i = 0; i < s->count; i++) {
        const uint32_t w = s->games[i];
        Row r{ (int)(w >> 15 & 15), (int)(w >> 10 & 31), (int)(w >> 5 & 31), (int)(w & 31) };
        const int dn = days_from_civil(year + (r.m < 6), r.m + 1, r.d + 1);
        rows.push_back({ dn, r });
        if (dn - day0 >= 0 && dn - day0 < 400) busy_day[dn - day0] = 1;
    }
    int best_len = 0, best_mid = -1, run = 0, run_start = 0;
    for (int dn = days_from_civil(year + 1, 1, 20); dn <= days_from_civil(year + 1, 2, 20); dn++) {
        if (busy_day[dn - day0]) { run = 0; continue; }
        if (run == 0) run_start = dn;
        run++;
        if (run > best_len) { best_len = run; best_mid = run_start + run / 2; }
    }
    if (best_mid < 0) return false;
    std::vector<char> busy_team(32, 0);
    for (auto& g : rows) if (g.first == best_mid) busy_team[g.second.home] = busy_team[g.second.away] = 1;
    star_team = 0;
    while (star_team < 32 && busy_team[star_team]) star_team++;
    if (star_team == 32) return false;
    int y, m, d;
    civil_from_days(best_mid, y, m, d);
    rows.push_back({ best_mid, Row{ m - 1, d - 1, star_team, star_team } });
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    out.clear();
    for (auto& g : rows) out.push_back(g.second);
    star_day = best_mid;
    return true;
}

/* The next seasons' template: the calendar a week later (Puck Peak's future_rows: read as 2026-27, or
 * 2027-28 when it has a game on 29 February). */
std::vector<Row> future_rows(const std::vector<Row>& rows)
{
    bool leap = false;
    for (const Row& r : rows) leap |= r.m == 1 && r.d == 28;
    const int first = leap ? 2027 : 2026;
    std::vector<Row> out;
    for (const Row& r : rows) {
        int y, m, d;
        civil_from_days(days_from_civil(first + (r.m < 6), r.m + 1, r.d + 1) + 7, y, m, d);
        out.push_back(Row{ m - 1, d - 1, r.home, r.away });
    }
    return out;
}

/* The farm league's calendar, teams by farm place 0-31: the real AHL season (theahl.com), clubs placed by
 * the game's native AHL slot table whatever a roster names its slots (the user, 11-23: mods rename them);
 * 2021-22 has no Coachella Valley yet (Seattle shared Charlotte), so place 30 has no games that year.
 * Without one: 72 game days from the NHL's opening week to its last week, every club plays each day (a
 * round robin of 32: 31 rounds, played 2 1/3 times, home and away alternating). */
std::vector<Row> ahl_rows(int year)
{
    std::vector<Row> out;
    if (const T32Season* a = ahl_season_of(year)) {
        for (unsigned i = 0; i < a->count; i++) {
            const uint32_t w = a->games[i];
            out.push_back(Row{ (int)(w >> 15 & 15), (int)(w >> 10 & 31), (int)(w >> 5 & 31), (int)(w & 31) });
        }
        return out;
    }
    const T32Season* s = season_of(year);
    if (!s || !s->count) return out;
    auto day_of = [&](uint32_t w) { const int m = (int)(w >> 15 & 15), d = (int)(w >> 10 & 31); return days_from_civil(year + (m < 6), m + 1, d + 1); };
    const int a = day_of(s->games[0]) + 5, b = day_of(s->games[s->count - 1]) - 2;
    const int rounds = 72;
    for (int r = 0; r < rounds; r++) {
        int y, m, d;
        civil_from_days(a + (int)((long long)(b - a) * r / (rounds - 1)), y, m, d);
        const int q = r % 31, cycle = r / 31;
        for (int i = 0; i < 16; i++) {
            const int x = i == 0 ? 31 : (q + i) % 31, z = i == 0 ? q : (q + 31 - i) % 31;
            const bool flip = ((i + q + cycle) & 1) != 0;
            out.push_back(Row{ m - 1, d - 1, flip ? z : x, flip ? x : z });
        }
    }
    return out;
}

bool write_rows(Tab& S, const std::vector<Row>& rows, std::string& err)
{
    if (rows.size() > S.cap()) { err = "calendar does not fit (" + std::to_string(rows.size()) + " > " + std::to_string(S.cap()) + ")"; return false; }
    const F idx = S.f("qEfv"), mo = S.f("pLKJ"), dy = S.f("iwsK"), hm = S.f("qkhY"), aw = S.f("rOMv");
    if (!idx.bits || !mo.bits || !dy.bits || !hm.bits || !aw.bits) { err = "calendar fields"; return false; }
    const uint32_t used = std::max<uint32_t>(S.cnt(), (uint32_t)rows.size());
    for (uint32_t r = 0; r < used; r++) memset(S.row(r), 0, S.recb());
    for (uint32_t i = 0; i < rows.size(); i++) {
        S.set(i, idx, i); S.set(i, mo, rows[i].m); S.set(i, dy, rows[i].d);
        S.set(i, hm, rows[i].home); S.set(i, aw, rows[i].away);
    }
    S.set_cnt((uint32_t)rows.size());
    return true;
}

/* ---- teams ---- */
/* NHL divisions 2021-27 by slot: 3 Pacific, 4 Central (conference 1), 5 Atlantic, 6 Metropolitan (2). */
const uint8_t kDivision[32] = { 3, 4, 5, 5, 3, 6, 4, 4, 6, 4, 5, 3, 5, 3, 4, 5,
                                4, 6, 6, 6, 5, 6, 4, 6, 4, 3, 5, 5, 3, 6, 3, 3 };
/* Puck Peak's FARM_DIVISIONS (the 32-team code fills the AHL divisions with these slots). */
struct FarmDiv { int division, conference; int slots[10]; };
const FarmDiv kFarmDivs[] = {
    { 12, 8, { 52, 38, 41, 44, 45, 50, 58, -1 } },
    { 13, 8, { 60, 33, 56, 37, 46, 53, 54, 55, -1 } },     /* + the two clubs past 61 */
    { 10, 9, { 36, 39, 40, 43, 48, 47, 61, -1 } },
    { 11, 9, { 34, 42, 35, 51, 49, 57, 59, 32, -1 } },
};
const int kAhlPacific[4] = { 1, 7, 8, 13 };   /* league, leaguegroup, conferencegroup, divisiongroup */

struct Club { const char* abbr[4]; const char* word[3]; };
const Club kCoachella = { { "CV", "CVF", "CVB", nullptr }, { "Firebirds", "Coachella", nullptr } };
const Club kHenderson = { { "HEN", "HSK", nullptr, nullptr }, { "Silver Knights", "Henderson", nullptr } };
/* [NHL-LC] Roster families that keep the real All-Star teams in slots 30 / 31 hold these as custom teams. */
const Club kSeattle = { { "SEA", nullptr, nullptr, nullptr }, { "Kraken", nullptr, nullptr } };
const Club kVegas = { { "VGK", "VGS", nullptr, nullptr }, { "Golden Knights", nullptr, nullptr } };
const Club kUtah = { { "UTM", "UTA", "UTAH", nullptr }, { "Mammoth", nullptr, nullptr } };

/* The custom slot (222-251, switched on) named like `c`; with several, the one with most players. */
int find_club(Tab& T, const std::vector<int>& members, const Club& c)
{
    const F on = T.f("NYKk"), abbr = T.f("nnsx"), art = T.f("RPbr"), full = T.f("JkmY");
    int best = -1;
    for (uint32_t s = 222; s < std::min<uint32_t>(252, T.cnt()); s++) {
        if (!T.get(s, on)) continue;
        const std::string a = T.str(s, abbr), r = T.str(s, art), n = T.str(s, full);
        bool hit = false;
        for (const char* x : c.abbr) if (x && (a == x || r == x)) hit = true;
        for (const char* x : c.word) if (x && n.find(x) != std::string::npos) hit = true;
        if (hit && (best < 0 || members[s] > members[best])) best = (int)s;
    }
    return best;
}

unsigned rights_depth(const char table[4], const char field[4], unsigned bits, void*)
{
    return memcmp(table, "cPbu", 4) == 0 && memcmp(field, "WBbd", 4) == 0 && bits < 6 ? 6 : bits;
}

/* The roster's own year (autumn year - 2015): birth years are stored as real - 1900 - that, so draft
 * year - birth year is 18 (19 when born after 15 September) + that for a first-round pick. */
int roster_year_k(Tab& P)
{
    const F dy = P.f("WzKY"), rd = P.f("Ujcc"), by = P.f("dnFq"), bm = P.f("pLKJ"), bd = P.f("iwsK");
    std::map<int, int> votes;
    for (uint32_t r = 0; r < P.cnt(); r++) {
        const int draft = (int)P.get(r, dy), born = (int)P.get(r, by);
        if (P.get(r, rd) != 1 || draft == 0 || draft == 255 || born == 0) continue;
        const int m = (int)P.get(r, bm), d = (int)P.get(r, bd);
        votes[draft - born - ((m > 8 || (m == 8 && d > 14)) ? 19 : 18)]++;
    }
    int best = -1000, n = 0, total = 0;
    for (auto& v : votes) { total += v.second; if (v.second > n) { n = v.second; best = v.first; } }
    return total >= 50 && best >= 0 && best <= 20 ? best : -1;
}

}  // namespace t32r
using namespace t32r;

/* [NHL-LC] Reads a season file (the league server writes it into the season's mod):
 *   year = 2026                                      the autumn year
 *   cap = 2026 76900000 104000000 850000 1025000     season, floor, cap, lowest and highest rookie salary
 *   nhl = 10 7 5 12                                  a game: month, day, home, away (slots 0-31)
 *   ahl = 10 9 0 31                                  the same for the farm league (places 0-31)
 * ';' starts a comment; the cap lines are consecutive seasons from the first on. Returns the year; 0 = no
 * such file, or one that is not used (err says why). */
int t32_season_file(const char* path, std::string& err)
{
    err.clear();
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    FileSeason s;
    char line[256];
    int no = 0;
    while (err.empty() && fgets(line, sizeof line, f)) {
        no++;
        if (char* c = strchr(line, ';')) *c = 0;
        char key[8] = "";
        long v[5] = {};
        const int n = sscanf(line, " %7[a-z] = %ld %ld %ld %ld %ld", key, &v[0], &v[1], &v[2], &v[3], &v[4]) - 1;
        if (n < 0) continue;       /* empty or a comment */
        const std::string k = key;
        if (k == "year" && n == 1) s.year = (int)v[0];
        else if (k == "cap" && n == 5 && (s.caps.empty() || v[0] == s.caps.back().year + 1))
            s.caps.push_back(Cap{ (int)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3], (unsigned)v[4] });
        else if ((k == "nhl" || k == "ahl") && n == 4 && v[0] >= 1 && v[0] <= 12 && v[1] >= 1 && v[1] <= 31
                 && v[2] >= 0 && v[2] < 32 && v[3] >= 0 && v[3] < 32 && v[2] != v[3])
            (k == "nhl" ? s.nhl : s.ahl).push_back((uint32_t)((v[0] - 1) << 15 | (v[1] - 1) << 10 | v[2] << 5 | v[3]));
        else err = "line " + std::to_string(no) + " is not understood";
    }
    fclose(f);
    if (err.empty() && (s.year < 2016 || s.year > 2078)) err = "no usable year";   /* birth years are 7 bits from 1907 */
    if (err.empty() && (s.nhl.empty() || s.nhl.size() > 1344 || s.ahl.size() > 1180)) err = "too few or too many games";
    if (!err.empty()) return 0;
    for (std::vector<uint32_t>* g : { &s.nhl, &s.ahl })      /* date order, August first */
        std::stable_sort(g->begin(), g->end(), [](uint32_t a, uint32_t b) {
            auto day = [](uint32_t w) { return (((w >> 15 & 15) + 5) % 12) << 5 | (w >> 10 & 31); };
            return day(a) < day(b);
        });
    g_file = std::move(s);
    g_file.nhl_season = T32Season{ g_file.year, g_file.nhl.data(), (unsigned)g_file.nhl.size() };
    g_file.ahl_season = T32Season{ g_file.year, g_file.ahl.data(), (unsigned)g_file.ahl.size() };
    return g_file.year;
}

/* The chosen season's floor / cap (rows 0 / 1) and lowest / highest rookie salary (rows 3 / 4) for the
 * game's season number `season` (0 = the first), in dollars: the patched 0x4A8C00 (Puck Peak stage X). */
extern "C" unsigned nhl_t32_cap(int row, int season)
{
    const Cap& c = cap_of(2015 + nhl_t32_k + std::max(season, 0));
    switch (row) { case 0: return c.floor; case 1: return c.cap; case 3: return c.lowest; case 4: return c.rookie; default: return 0; }
}

/* The league database's next-season calendars (nhlfutureschedule, ahlschedule) for the chosen season:
 * the game makes season 2 on from the roster in memory, or from these. */
bool t32_league_calendars(std::vector<uint8_t>& db, uint32_t& dbsize, std::string& err)
{
    std::vector<Row> rows;
    int star = 0, star_day = 0;
    if (!season_rows(2015 + nhl_t32_own_k, rows, star, star_day)) { err = "no schedule for the season"; return false; }
    const std::vector<Row> fut = future_rows(rows), ahl = ahl_rows(2015 + nhl_t32_own_k);
    Tab A;
    if (A.open(db, "AJKN") && A.cap() < ahl.size() && !nhlr_resize(db, dbsize, "AJKN", 1180, 0)) { err = nhl_roster_last_error; return false; }
    Tab B;
    if (!B.open(db, "byED") || !write_rows(B, fut, err)) { if (err.empty()) err = "no byED"; return false; }
    if (!A.open(db, "AJKN") || !write_rows(A, ahl, err)) { if (err.empty()) err = "no AJKN"; return false; }
    return true;
}

/* Who plays where (ulGe entries (team slot, link) -> caBZ (link -> player id) -> cPbu row) and the
 * roster's Coachella Valley / Henderson custom slots (-1 = none). T / P are opened on db. */
static bool roster_teams(std::vector<uint8_t>& db, Tab& T, Tab& P, std::vector<std::vector<uint32_t>>& on_team, int& cv, int& hn)
{
    Tab U, C;
    if (!T.open(db, "ttOk") || !P.open(db, "cPbu") || !U.open(db, "ulGe") || !C.open(db, "caBZ")) return false;
    std::map<uint32_t, uint32_t> row_of_pid, pid_of_link;
    { const F id = P.f("zIBw"); for (uint32_t r = 0; r < P.cnt(); r++) row_of_pid[(uint32_t)P.get(r, id)] = r; }
    { const F li = C.f("qEfv"), pi = C.f("qFky"); for (uint32_t r = 0; r < C.cnt(); r++) pid_of_link[(uint32_t)C.get(r, li)] = (uint32_t)C.get(r, pi); }
    on_team.assign(256, {});
    {
        const F tm = U.f("BSXd"), li = U.f("TWSX");
        for (uint32_t e = 0; e < U.cnt(); e++) {
            const uint32_t team = (uint32_t)U.get(e, tm);
            auto p = pid_of_link.find((uint32_t)U.get(e, li));
            if (team < 256 && p != pid_of_link.end()) {
                auto r = row_of_pid.find(p->second);
                if (r != row_of_pid.end()) on_team[team].push_back(r->second);
            }
        }
    }
    std::vector<int> members(256);
    for (int s = 0; s < 256; s++) members[s] = (int)on_team[s].size();
    cv = find_club(T, members, kCoachella); hn = find_club(T, members, kHenderson);
    return true;
}

int nhlr_narrow(std::vector<uint8_t>& db, uint32_t dbsize, const char t[4], const char f[4], unsigned to, int* blocked);

/* [NHL-LC] A roster family that keeps the All-Star teams in slots 30 / 31 and Seattle / Vegas as custom
 * teams (seen: the 2026-27 community roster, Kraken in 228, Golden Knights in 226, Utah's players in slot
 * 22 under Arizona's name plus a custom "Mammoth"). The converter below expects Seattle / Vegas in 30 / 31,
 * so this moves them there first:
 *  - roster entries (ulGe): the All-Star lists go to EASHL 1 / 2 (220 / 221, where the converter puts the
 *    All-Star teams), Seattle's / Vegas's entries take 30 / 31; an entry's key is team * 40 + n.
 *  - player bio team (cPbu.BSXd = slot + 1) follows.
 *  - team rows 30 / 31 get the club's names, rink, colours and audio; art id and art code stay (jerseys
 *    and the name lookup go by them). The emptied custom teams are switched off.
 *  - slot 22 gets Utah's names, rink and colours when the roster has a custom Utah team.
 * Returns the number of roster entries moved to 30 / 31; 0 = not such a roster, nothing changed. */
static int t32_relocate_clubs(std::vector<uint8_t>& db, const std::vector<std::vector<uint32_t>>& on_team)
{
    Tab T, P, U;
    if (!T.open(db, "ttOk") || !P.open(db, "cPbu") || !U.open(db, "ulGe") || T.cnt() < 252) return 0;
    std::vector<int> members(256);
    for (int s = 0; s < 256; s++) members[s] = (int)on_team[s].size();
    const int sea = find_club(T, members, kSeattle), veg = find_club(T, members, kVegas);
    if (sea < 0 || veg < 0 || sea == veg || members[sea] < 15 || members[veg] < 15) return 0;
    /* slots 30 / 31 are All-Star lists when their players also play for one of the clubs 0-29 */
    std::vector<uint8_t> in_club(P.cnt(), 0);
    for (int s = 0; s < 30; s++) for (uint32_t r : on_team[s]) in_club[r] = 1;
    for (int s : { 30, 31 }) {
        int both = 0;
        for (uint32_t r : on_team[s]) both += in_club[r];
        if (members[s] && both * 2 < members[s]) return 0;   /* a club of its own already */
    }
    const int to_of[4][2] = { { 30, 220 }, { 31, 221 }, { sea, 30 }, { veg, 31 } };
    const F tm = U.f("BSXd"), key = U.f("XWot");
    if (!tm.bits || !key.bits) return 0;
    for (const auto& mv : to_of) if (members[mv[0]] > 40) return 0;
    if (members[220] || members[221]) return 0;
    int moved = 0;
    for (const auto& mv : to_of) {      /* in this order: 30 / 31 are emptied before they are filled */
        int n = 0;
        for (uint32_t e = 0; e < U.cnt(); e++)
            if ((int)U.get(e, tm) == mv[0]) {
                U.set(e, tm, (uint64_t)mv[1]);
                U.set(e, key, (uint64_t)mv[1] * 40 + n++);
                if (mv[1] < 32) moved++;
            }
    }
    {
        const F bt = P.f("BSXd");
        for (uint32_t r = 0; r < P.cnt(); r++) {
            const int t = (int)P.get(r, bt) - 1;
            if (t == sea) P.set(r, bt, 31); else if (t == veg) P.set(r, bt, 32);
        }
    }
    struct Name { int slot, from; const char *full, *city, *abbr; };
    const int utah = find_club(T, members, kUtah);
    const Name names[3] = { { 30, sea, "Seattle Kraken", "Seattle", "SEA" }, { 31, veg, "Vegas Golden Knights", "Vegas", "VGK" },
                            { 22, utah, "Utah Mammoth", "Utah", "UTA" } };
    const F full = T.f("JkmY"), shrt = T.f("ITNQ"), abbr = T.f("nnsx"), on = T.f("NYKk");
    static const char* const kLook[] = { "aDub", "Nzao", "AmXZ", "jeqM", "QWUE", "dfLX", "mHCi", "FvEq" };   /* rink, audio, colours */
    for (const Name& x : names) {
        if (x.from < 0) continue;
        T.set_str(x.slot, full, x.full); T.set_str(x.slot, shrt, x.city); T.set_str(x.slot, abbr, x.abbr);
        for (const char* n : kLook) { const F f = T.f(n); if (f.bits) T.set(x.slot, f, T.get(x.from, f)); }
        if (x.slot >= 30) T.set(x.from, on, 0);
    }
    printf("[t32] roster: Seattle / Vegas moved from custom teams %d / %d to slots 30 / 31 (%d players), "
           "All-Star lists to 220 / 221%s\n", sea, veg, moved, utah >= 0 ? ", slot 22 named Utah" : "");
    return moved;
}

/* The converter (nhl_roster_convert while 32 teams are on). 1 = changed, 0 = left as it is.
 * [#355] A roster that is not converted (no Coachella Valley / Henderson: the stock roster or any
 * 30-team one) still gets its player rights (exhibitionplayerbiotable.proteam) in the 6 bits the
 * 32-team game's description gives that field (nhl_t32.cpp fit_meta); with 5 the game reads every
 * player record shifted (seen on NHL 15's stock roster save, NHL 15 #362). t32_save narrows it back. */
int t32_convert(std::vector<uint8_t>& db_in, uint32_t& dbsize_in)
{
    if (!nhl_t32_on) return 0;
    const int k = nhl_t32_own_k, year = 2015 + k;
    std::vector<std::vector<uint32_t>> on_team;
    int cv = -1, hn = -1;
    {
        Tab T0, P0;
        if (!roster_teams(db_in, T0, P0, on_team, cv, hn)) {
            printf("[t32] roster: tables missing, not converted\n");
            return 0;
        }
        nhl_t32_farm[0] = cv >= 0 ? cv : 234;
        nhl_t32_farm[1] = hn >= 0 ? hn : 235;
        if (P0.f("WBbd").bits >= 6) {
            printf("[t32] roster: already a 32-team roster, farm clubs %d / %d\n", nhl_t32_farm[0], nhl_t32_farm[1]);
            return 0;
        }
    }

    /* rights: 6 bits (every roster the 32-team game loads) */
    {
        std::vector<uint8_t> w = db_in;
        int widened = 0;
        if (!nhlr_widen(w, dbsize_in, rights_depth, nullptr, &widened) || widened != 1) {
            printf("[t32] roster: rights not widened (%s), not converted\n", nhl_roster_last_error);
            return 0;
        }
        db_in.swap(w);
    }
    if (cv < 0 || hn < 0) {
        printf("[t32] roster: no Coachella Valley / Henderson team among the custom teams: kept as a 30-team roster "
               "(player rights widened to the 32-team game's 6 bits)\n");
        return 1;
    }
    if (!season_of(year)) { printf("[t32] roster: no schedule for %d, not converted (rights widened)\n", year); return 1; }

    std::vector<uint8_t> db = db_in;
    uint32_t dbsize = dbsize_in;
    Tab T, P;
    if (t32_relocate_clubs(db, on_team)) {
        int cv2 = -1, hn2 = -1;
        roster_teams(db, T, P, on_team, cv2, hn2);   /* who plays where, after the move */
    }
    T.open(db, "ttOk"); P.open(db, "cPbu");
    const F wb = P.f("WBbd"), pos = P.f("aljv"), born = P.f("dnFq"), clen = P.f("GDhI"), cpay = P.f("dhKk");
    const F xlen = P.f("IrlK"), xpay = P.f("IzRv"), two = P.f("DVoL");

    /* years and money from the roster's own year */
    const int rk = roster_year_k(P);
    const int shift = rk >= 0 ? rk - k : 0;
    if (shift)
        for (uint32_t r = 0; r < P.cnt(); r++) {
            const int b = (int)P.get(r, born);
            if (b) P.set(r, born, (uint64_t)std::min(std::max(b + shift, 1), 255));
        }
    const double factor = (rk >= 6 ? cap_of(2015 + rk).cap : kGameCap) / kGameCap;
    for (uint32_t r = 0; r < P.cnt(); r++)
        for (F f : { cpay, xpay }) {
            const uint64_t v = P.get(r, f);
            if (v) P.set(r, f, (uint64_t)std::min<double>((double)P.mask(f), std::max(1.0, (double)v * factor + 0.5)));
        }
    Tab K;
    int picks = 0;
    if (K.open(db, "vaHq")) {
        const F py = K.f("dnFq");
        uint64_t low = 255;
        for (uint32_t r = 0; r < K.cnt(); r++) low = std::min(low, K.get(r, py));
        if (low <= 120)
            for (uint32_t r = 0; r < K.cnt(); r++, picks++) K.set(r, py, std::min<uint64_t>(K.get(r, py) + k, 255));
    }

    /* Seattle's / Vegas's players hold their team's rights */
    int sv_rights = 0;
    for (int s : { 30, 31 })
        for (uint32_t r : on_team[s])
            if (P.get(r, wb) == 0) { P.set(r, wb, (uint64_t)s + 1); sv_rights++; }

    /* teams */
    const F conf = T.f("uTwO"), div = T.f("KMGC"), aff = T.f("TxsC"), lg = T.f("jjMx"), lgg = T.f("lBIi"), on = T.f("NYKk");
    int div_changed = 0;
    for (uint32_t s = 0; s < 32; s++) {
        const uint64_t d = kDivision[s], c = d <= 4 ? 1 : 2;
        if (T.get(s, div) != d || T.get(s, conf) != c) { T.set(s, div, d); T.set(s, conf, c); div_changed++; }
    }
    T.set(30, aff, 0); T.set(31, aff, 0);
    {   /* the team lists sort by shortname (city): "EAS" / "WES" put Seattle between Detroit and Edmonton (user,
         * t32play4). Puck Peak's NHL_NAMES city; names and logos come by art code / art id, untouched. */
        const F shrt = T.f("ITNQ");
        T.set_str(30, shrt, "Seattle"); T.set_str(31, shrt, "Vegas");
    }
    for (const FarmDiv& fd : kFarmDivs)
        for (int i = 0; fd.slots[i] >= 0; i++) { T.set(fd.slots[i], conf, fd.conference); T.set(fd.slots[i], div, fd.division); }
    for (int s : { cv, hn }) {
        T.set(s, lg, kAhlPacific[0]); T.set(s, lgg, kAhlPacific[1]); T.set(s, conf, kAhlPacific[2]); T.set(s, div, kAhlPacific[3]);
        T.set(s, on, 1);
    }
    {   /* All-Stars in EASHL 1 / 2 (Puck Peak ALL_STAR_LOOK / ALL_STAR_RINK) */
        const F full = T.f("JkmY"), shrt = T.f("ITNQ"), abbr = T.f("nnsx");
        const F art = T.f("rnOl"), arena = T.f("aDub"), tunnel = T.f("XZtS"), spot = T.f("QmTT"), audio = T.f("Nzao");
        struct Star { int slot; const char *full, *shrt, *abbr; int group, art, audio; };
        /* [NHL-LC] The All-Star teams get art ids of their own (kStarArt, answered with the game's All-Star
         * files, nhl_art_alias): on 30 / 31 they showed Seattle's / Vegas's logos once a mod gives those
         * art ids the clubs' look. Their two jerseys are the All-Star default pair (variants 4 / 5 of the
         * rows of team 30 / 31), under the new art id. */
        const Star stars[2] = { { 220, "Eastern All-Stars", "East", "EAS", 2, kStarArt[0], 1378 }, { 221, "Western All-Stars", "West", "WES", 1, kStarArt[1], 1323 } };
        Tab J;
        const bool jerseys = J.open(db, "wgjx");
        const F jt = J.f("gXCm"), ja = J.f("LQDG"), jv = J.f("TccF"), ji = J.f("xnYt");
        for (int i = 0; i < 2; i++) {
            const Star& x = stars[i];
            T.set_str(x.slot, full, x.full); T.set_str(x.slot, shrt, x.shrt); T.set_str(x.slot, abbr, x.abbr);
            T.set(x.slot, conf, x.group); T.set(x.slot, div, x.group);
            T.set(x.slot, art, x.art); T.set(x.slot, arena, 30); T.set(x.slot, tunnel, 30); T.set(x.slot, spot, 30); T.set(x.slot, audio, x.audio);
            if (!jerseys || !jt.bits || !ja.bits || !jv.bits || !ji.bits) continue;
            for (uint32_t r = 0; r < J.cnt(); r++) {
                if ((int)J.get(r, jt) != x.slot || J.get(r, ji) > 1) continue;
                const uint64_t idx = J.get(r, ji);
                for (uint32_t s = 0; s < J.cnt(); s++)
                    if ((int)J.get(s, jt) == 30 + i && J.get(s, jv) == 4 + idx) {
                        memcpy(J.row(r), J.row(s), J.recb());
                        J.set(r, jt, (uint64_t)x.slot); J.set(r, ji, idx); J.set(r, ja, (uint64_t)x.art);
                        break;
                    }
            }
        }
    }

    /* every farm club holds 6 F / 2 D / 1 G of its NHL team's players with a deal */
    const Cap& now = cap_of(year);
    int farm_rights = 0, farm_short = 0;
    for (int n = 0; n < 32; n++) {
        const int farm = n == 30 ? cv : n == 31 ? hn : (int)T.get(n, aff) - 1;
        if (farm < 32 || farm >= 256) continue;
        int held[3] = { 0, 0, 0 };
        std::vector<uint32_t> free_[3];
        auto kind = [&](uint32_t r) { const uint64_t p = P.get(r, pos); return p == 4 ? 2 : p == 3 ? 1 : 0; };
        std::vector<uint32_t> seen;
        for (uint32_t r : on_team[farm]) {
            if (std::find(seen.begin(), seen.end(), r) != seen.end()) continue;
            seen.push_back(r);
            const uint64_t rights = P.get(r, wb);
            if (rights == (uint64_t)n + 1 && P.get(r, clen) && P.get(r, cpay)) held[kind(r)]++;
            else if (rights == 0) free_[kind(r)].push_back(r);
        }
        const int want[3] = { 6, 2, 1 };
        for (int t = 0; t < 3; t++) {
            std::stable_sort(free_[t].begin(), free_[t].end(), [&](uint32_t a, uint32_t b) { return P.get(a, born) > P.get(b, born); });
            for (size_t i = 0; i < free_[t].size() && held[t] < want[t]; i++, held[t]++, farm_rights++) {
                const uint32_t r = free_[t][i];
                P.set(r, wb, (uint64_t)n + 1);
                if (!P.get(r, clen) || !P.get(r, cpay)) {   /* clubs.two_way: entry level when 22 or younger */
                    const bool young = P.get(r, born) >= 93;
                    P.set(r, clen, young ? 3 : 1);
                    P.set(r, cpay, std::max(1u, (young ? now.rookie : now.lowest) / 5000));
                    P.set(r, xlen, 0); P.set(r, xpay, 0);
                }
                P.set(r, two, 1);
            }
            if (held[t] < want[t]) farm_short++;
        }
    }

    /* calendars */
    std::vector<Row> rows;
    int star = 0, star_day = 0;
    std::string err;
    if (!season_rows(year, rows, star, star_day)) { printf("[t32] roster: no All-Star day in %d-%02d, not converted (rights widened)\n", year, (year + 1) % 100); return 1; }
    const std::vector<Row> fut = future_rows(rows), ahl = ahl_rows(year);
    Tab S, W, B, A;
    if (!S.open(db, "ihmS") || !W.open(db, "Iwiq") || !B.open(db, "byED") || !A.open(db, "AJKN")
        || !write_rows(S, rows, err) || !write_rows(W, rows, err) || !write_rows(B, fut, err) || !write_rows(A, ahl, err)) {
        printf("[t32] roster: calendar not written (%s), not converted (rights widened)\n", err.empty() ? "table missing" : err.c_str());
        return 1;
    }

    db_in.swap(db);
    dbsize_in = dbsize;
    int sy, sm, sd;
    civil_from_days(star_day, sy, sm, sd);
    printf("[t32] roster converted for %d-%02d: roster year %d-%02d (ages %+d), money x%.3f, picks %+d (%d), "
           "Seattle/Vegas rights %d, farm clubs Coachella %d / Henderson %d, farm rights %d%s, divisions changed %d, "
           "calendar %zu rows (All-Star %d-%02d-%02d, slot %d), next seasons %zu, AHL %zu\n",
           year, (year + 1) % 100, rk >= 0 ? 2015 + rk : year, ((rk >= 0 ? 2015 + rk : year) + 1) % 100, -shift, factor,
           picks ? k : 0, picks, sv_rights, cv, hn, farm_rights, farm_short ? " (some clubs short)" : "", div_changed,
           rows.size(), sy, sm, sd, star, fut.size(), ahl.size());
    return 1;
}

/* [#355] Save while 32 teams are on: a 30-team roster (no Coachella Valley / Henderson) gets its 5-bit
 * player rights back when every value fits, so the file still loads with 32 teams off (and on RPCS3 /
 * a PS3) and is widened again at the next 32-team load. A converted roster keeps 6 bits: that is its
 * "already converted" mark, and Vegas is 32. 1 = changed. */
int t32_save(std::vector<uint8_t>& db, uint32_t dbsize)
{
    if (!nhl_t32_on) return 0;
    Tab T, P;
    std::vector<std::vector<uint32_t>> on_team;
    int cv = -1, hn = -1;
    if (!roster_teams(db, T, P, on_team, cv, hn) || P.f("WBbd").bits < 6 || (cv >= 0 && hn >= 0)) return 0;
    int blocked = 0;
    if (!nhlr_narrow(db, dbsize, "cPbu", "WBbd", 5, &blocked)) {
        if (blocked) printf("[t32] roster save: player rights keep 6 bits (a player of team 32): this roster now needs 32 teams on\n");
        return 0;
    }
    printf("[t32] roster save: a 30-team roster, player rights back to 5 bits (loads with 32 teams off too)\n");
    return 1;
}

/* Test tool: convert a roster file for season `year` as the game would load it (rtest32 --convert). */
/* [NHL local patch #331] Stock team names (setting [game] stock_names / NHL_STOCK_NAMES=1): every built-in
 * team slot 0-221 of a roster gets the game's own full name and art abbreviation (the name-lookup key) back
 * from the stock database (cacheboot.big db/nhlng.db), as the roster loads. The game's database only lines up with
 * the stock names (the user, 11-23: a mod's own names do not show). Custom teams 222-251 have no stock
 * name and keep theirs (Coachella Valley / Henderson are found there by name). */
bool nhl_t32_stock_db(std::vector<uint8_t>& db);   /* nhl_t32.cpp */
int nhl_stock_names_convert(std::vector<uint8_t>& db, uint32_t& /*dbsize*/)
{
    static std::vector<uint8_t> stock;
    static int state = 0;   /* 0 not read, 1 read, -1 not readable */
    if (state == 0) {
        state = nhl_t32_stock_db(stock) && stock.size() > 0x20 ? 1 : -1;
        if (state < 0) printf("[roster] stock team names: the game's own database could not be read\n");
    }
    if (state < 0) return 0;
    Tab S, T;
    if (!S.open(stock, "ttOk") || !T.open(db, "ttOk")) return 0;
    /* fullname and art abbreviation (the user, 11-23: the city and abbreviation may be custom). The game asks
     * the loc db for NHLTeamName_<art abbreviation> (Puck Peak docs/FORMAT.md): a mod's own code (CLE for
     * Lake Erie's slot) has no text -> blank name (t32play4). The logo comes by art id, which stays. */
    static const char* const kNameFields[] = { "JkmY", "RPbr" };
    int renamed = 0;
    const uint32_t kFirstCustom = 222;
    for (uint32_t s = 0; s < kFirstCustom && s < S.cnt() && s < T.cnt(); s++) {
        bool diff = false;
        for (const char* n : kNameFields) {
            const F a = S.f(n), b = T.f(n);
            if (!a.bits || a.type != 0 || b.type != 0 || a.bits != b.bits) continue;
            const std::string v = S.str(s, a);
            if (T.str(s, b) != v) { T.set_str(s, b, v.c_str()); diff = true; }
        }
        renamed += diff;
    }
    printf("[roster] stock team names: %d of %u teams renamed\n", renamed, kFirstCustom);
    return renamed > 0;
}

extern "C" int nhl_t32_season_file(const char* path)
{
    std::string err;
    const int year = t32_season_file(path, err);
    if (!err.empty()) fprintf(stderr, "%s\n", err.c_str());
    return year;
}

extern "C" int nhl_t32_convert_file(const char* in_path, const char* out_path, int year, unsigned calendar_rows)
{
    FILE* f = fopen(in_path, "rb");
    if (!f) return 0;
    std::vector<uint8_t> in;
    fseek(f, 0, SEEK_END); in.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET);
    const bool rd = fread(in.data(), 1, in.size(), f) == in.size();
    fclose(f);
    std::vector<uint8_t> db; uint32_t dbsize = 0;
    if (!rd || !nhlr_unpack(in.data(), in.size(), db, dbsize)) { fprintf(stderr, "unpack: %s\n", nhl_roster_last_error); return 0; }
    for (const char* t : { "ihmS", "byED" }) nhlr_resize(db, dbsize, t, calendar_rows, 0xDB);
    nhl_t32_on = 1; nhl_t32_k = nhl_t32_own_k = year - 2015;
    if (t32_convert(db, dbsize) <= 0) return 0;
    uint8_t* o = nullptr; size_t on = 0;
    if (!nhlr_pack(in.data(), db, dbsize, &o, &on)) { fprintf(stderr, "pack: %s\n", nhl_roster_last_error); return 0; }
    FILE* g = fopen(out_path, "wb");
    const bool ok = g && fwrite(o, 1, on, g) == on;
    if (g) fclose(g);
    free(o);
    return ok;
}
