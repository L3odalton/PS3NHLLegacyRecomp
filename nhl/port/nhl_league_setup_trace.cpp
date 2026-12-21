/* NHL: league set-up trace (diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1).
 *
 * The game keeps a league's parameters in a table of states. Offline (Be a GM,
 * Season) its league set-up writes them all; for an online league it writes a
 * few and expects a server to hold the rest. This trace logs what the game
 * itself writes, so a replacement server can supply the same values:
 *
 *   which 1  func_0022BA9C(manager r3, type r4, value r5, r6, r7): a state is
 *            written.
 *   which 2  func_0027C08C(league r3, definition r4, mode r5): offline set-up
 *            of one tier.
 *   which 3  func_00288A18(manager r3, definition r4, league r5): offline
 *            set-up of one league.
 *   which 4  func_002C6530(definition r3): online set-up.
 *   which 5  func_007336E8: a date is built; each caller is logged once.
 *   which 6  func_0039AB2C(standings r3, group r4): a standings list is
 *            narrowed to one group of the team tree.
 *   which 7  func_003A43D8(standings r3, slot r4, value r5): a standings
 *            filter is set; slot 0 is the group.
 *   which 8  func_00124AC8(tree r3, index r4): a node of the team tree is
 *            looked up by its position (depth first); the tree's upper two
 *            levels are dumped.
 *   which 9  func_001260B0(team stats r3): a team's points are computed from
 *            its record (+0x2C wins, +0x34 ties, +0x38 overtime wins, +0x3C
 *            overtime losses, +0x40 shootout wins, +0x44 shootout losses) and
 *            the points per result (+0x114 win, +0x118 tie, +0x11C overtime or
 *            shootout loss, +0x120 overtime or shootout win). Each new
 *            combination of caller, row and result is logged once.
 *   which 10 func_00276AE4(competition r3): the competition's phase (+0x1FC)
 *            moves on; the phase before is logged, then the date.
 *   which 11 func_0021E468(r3, team r4, roster r5): a roster is read from the
 *            offline league (+1 count, +2 player ids); reads of the all-star
 *            teams (60, 61) are logged with their callers, and the roster of
 *            the call before is dumped at the next call, filled.
 *   which 12 func_003E49F4(cache r3, arena r4, record r5): an arena record
 *            (0x7C bytes, +0 id) is stored in the online arena cache (+0x20
 *            records, +0x24 count): replaced if the id is there, else appended.
 *   which 13 func_003E48D8(cache r3, arena r4): the cache is searched; logged
 *            for arenas from 30 on (the all-star arena) with the cached ids.
 *   which 14 func_0020E2D0(request r3, reply r4): the reply of
 *            arena/info?arenaId=N arrived (request +4 id, reply +0x18 records).
 *   which 15 func_0021B048: a single game is set up (the game teams are filled,
 *            then the home arena is looked up).
 *   which 16 func_002A1A70(game team r3, r4, r5, r6, r7): a player is added
 *            to a game team (the teams are filled before 15). The last lines
 *            of 15/16 are kept and printed when an arena from 30 on is looked
 *            up (the all-star game), so they show that game and the ones
 *            before it.
 *   which 17 func_00218774 at 0x00218864 (after func_001BA864): the roster
 *            check before a game. Skaters r24-r23 >= 18, goalies r25-r26
 *            >= 2, r27 == 0 and state r3 5 or 6 pass; else the roster is
 *            fixed (func_001CA938 when the byte at 0x0240BD24 is set).
 *            Teams from 60 on always, the first 8 others.
 *   which 18-29 period advance and tick end steps, see their cases.
 *   which 30 func_00282B30: every competition is set to phase 9, the league
 *            is complete (league task 19 when the last season is reached).
 *   which 31 func_003C5150(draft r3): one online draft pick; logs the team
 *            draft lists (+0x190), the fallback ranking (+0x180) and the
 *            number of rookies, for the first six picks.
 *
 * For 2-4 the settings part of the league definition (+0x250 .. +0x347) is
 * dumped, with the modes the front end's league creator was built with. Every
 * call also reports the league manager's current date when it has changed.
 *
 * Read only: nothing in the game is altered. Addresses are those of the 1.01
 * program. Lines start with "[league]". */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "ppu_context.h"

extern "C" uint8_t* vm_base;   /* guest memory; guest words are big-endian */

namespace {

constexpr uint32_t kLeagueManagerPtr = 0x021DE66Cu;   /* +0xC first year, +0x10 current date, +0x30 mode */
constexpr uint32_t kLeagueCreatorPtr = 0x021EACCCu;   /* +0xC34 manager mode, +0xC38 front-end mode, +0xC3C extra */
constexpr uint32_t kDefSettings      = 0x250u;
constexpr uint32_t kDefSettingsEnd   = 0x348u;
constexpr uint32_t kGuestLimit       = 0xF0000000u;
constexpr int      kMaxDateCallers   = 256;

uint32_t rd32(uint32_t ea)
{
    const uint8_t* p = vm_base + ea;
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

bool readable(uint32_t ea) { return ea >= 0x10000u && ea < kGuestLimit; }

uint8_t rd8(uint32_t ea) { return vm_base[ea]; }

uint16_t rd16(uint32_t ea) { return uint16_t((uint32_t(vm_base[ea]) << 8) | vm_base[ea + 1]); }

/* Return addresses up the guest stack (back chain at +0, saved lr at +0x10 of the caller's frame). */
void log_chain(ppu_context* ctx, int depth)
{
    uint32_t sp = (uint32_t)ctx->gpr[1];
    fprintf(stderr, "[league]   called through:");
    for (int i = 0; i < depth && readable(sp); i++) {
        const uint32_t up = rd32(sp + 4);
        if (!readable(up) || up <= sp) break;
        fprintf(stderr, " %08X", rd32(up + 0x14));
        sp = up;
    }
    fprintf(stderr, "\n");
}

void report_date(uint32_t lr)
{
    static uint32_t last_date = 0xFFFFFFFFu, last_year = 0xFFFFFFFFu;
    const uint32_t mgr = rd32(kLeagueManagerPtr);
    if (!readable(mgr)) return;
    const uint32_t year = rd32(mgr + 0xC), date = rd32(mgr + 0x10);
    if (date == last_date && year == last_year) return;
    last_date = date; last_year = year;
    fprintf(stderr, "[league] manager %08X: first year %d, date %d (0x%X), mode %d, seen from lr=%08X\n",
            mgr, (int32_t)year, (int32_t)date, date, (int32_t)rd32(mgr + 0x30), lr);
}

void dump_definition(const char* what, uint32_t def, uint32_t lr)
{
    fprintf(stderr, "[league] %s: definition %08X lr=%08X\n", what, def, lr);
    const uint32_t creator = rd32(kLeagueCreatorPtr);
    if (readable(creator))
        fprintf(stderr, "[league]   creator %08X: manager mode %d, front-end mode %d, extra %d\n", creator,
                (int32_t)rd32(creator + 0xC34), (int32_t)rd32(creator + 0xC38), (int32_t)rd32(creator + 0xC3C));
    if (!readable(def)) return;
    for (uint32_t off = kDefSettings; off < kDefSettingsEnd; off += 0x20) {
        fprintf(stderr, "[league]   +%03X:", off);
        for (uint32_t i = 0; i < 0x20 && off + i < kDefSettingsEnd; i += 4)
            fprintf(stderr, " %d", (int32_t)rd32(def + off + i));
        fprintf(stderr, "\n");
    }
}

std::string game_lines;   /* lines of hooks 15/16 for the game being set up */
int game_count = 0;
int tuner_index = -1;     /* hook 42: index of the tuner check in progress */

}   // namespace

extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which)
{
    static int on = -1;
    if (on < 0) { const char* e = std::getenv("NHL_LEAGUE_SETUP_TRACE"); on = e ? std::atoi(e) : 0; }
    if (!on) return;
    const uint32_t lr = (uint32_t)ctx->lr;
    switch (which) {
    case 1:
        fprintf(stderr, "[league] state %d = %d (0x%X) r6=%d r7=%d lr=%08X\n", (int32_t)ctx->gpr[4],
                (int32_t)ctx->gpr[5], (uint32_t)ctx->gpr[5], (int32_t)ctx->gpr[6], (int32_t)ctx->gpr[7], lr);
        break;
    case 2:
        fprintf(stderr, "[league] offline tier set-up: league %08X mode %d\n", (uint32_t)ctx->gpr[3], (int32_t)ctx->gpr[5]);
        dump_definition("offline tier set-up", (uint32_t)ctx->gpr[4], lr);
        break;
    case 3:
        dump_definition("offline league set-up", (uint32_t)ctx->gpr[4], lr);
        break;
    case 4:
        dump_definition("online set-up", (uint32_t)ctx->gpr[3], lr);
        break;
    case 5: {
        static uint32_t seen[kMaxDateCallers];
        static int count = 0;
        int i = 0;
        while (i < count && seen[i] != lr) i++;
        if (i == count && count < kMaxDateCallers) {
            seen[count++] = lr;
            fprintf(stderr, "[league] date built by lr=%08X: r3=%d r4=%d r5=%d r6=%d\n", lr, (int32_t)ctx->gpr[3],
                    (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5], (int32_t)ctx->gpr[6]);
        }
        break;
    }
    case 6: {   /* func_0039AB2C(standings r3, group r4): rows of one group of the team tree */
        const uint32_t b = (uint32_t)ctx->gpr[3];
        fprintf(stderr, "[league] standings %08X filter: group %d, kind %d, year %d, tier %d, league %d, playoff %d, rows %d lr=%08X\n",
                b, (int32_t)ctx->gpr[4], (int32_t)rd32(b + 0x54), (int32_t)rd32(b + 0x44), (int32_t)rd32(b + 0x64),
                (int32_t)rd32(b + 0x68), (int32_t)rd32(b + 0x88), (int32_t)rd32(b + 0x30), lr);
        {   /* the list's entries (+0x24, 0x18 bytes each): +4 status, +8/+0xC saved record, +0x14 the team's row */
            static int dumps = 0, other_dumps = 0;
            const uint32_t list = rd32(b + 0x24);
            const int32_t n = (int32_t)rd32(b + 0x30);
            const bool after_clinch = lr == 0x003A59C0u;   /* end of func_003A51A0, after the playoff race */
            if ((after_clinch ? dumps < 4 : other_dumps < 2) && readable(list) && n > 0 && n <= 64) {
                (after_clinch ? dumps : other_dumps)++;
                for (int32_t k = 0; k < n; k++) {
                    const uint32_t e = list + (uint32_t)k * 0x18u, row = rd32(e + 0x14);
                    char name[16] = {0};
                    if (readable(row))
                        for (int c = 0; c < 15; c++) { const uint8_t ch = vm_base[row + 4 + c]; if (ch < 32 || ch > 126) break; name[c] = (char)ch; }
                    fprintf(stderr, "[league]   entry %2d: %08X %d %d %d %08X row %08X %-14s w %d l %d\n", k, rd32(e), (int32_t)rd32(e + 4),
                            (int32_t)rd32(e + 8), (int32_t)rd32(e + 0xC), rd32(e + 0x10), row, name,
                            readable(row) ? (int32_t)rd32(row + 0x2C) : 0, readable(row) ? (int32_t)rd32(row + 0x30) : 0);
                    const uint32_t obj = rd32(e + 0x10);   /* per-team object, 0xC8 apart */
                    if (k < 3 && readable(obj)) {
                        fprintf(stderr, "[league]     obj %08X:", obj);
                        for (uint32_t o = 0; o < 0xC8; o += 4) fprintf(stderr, "%s%08X", (o % 32) ? " " : "\n[league]       ", rd32(obj + o));
                        fprintf(stderr, "\n");
                    }
                    if (readable(row)) {   /* any word of value 2785 in the team's row (0x128 bytes) or object */
                        for (uint32_t o = 0; o < 0x128; o += 4)
                            if (rd32(row + o) == 2785u) fprintf(stderr, "[league]     row %08X +%03X = 2785\n", row, o);
                    }
                    if (readable(obj)) {
                        for (uint32_t o = 0; o < 0xC8; o += 4)
                            if (rd32(obj + o) == 2785u) fprintf(stderr, "[league]     obj %08X +%03X = 2785\n", obj, o);
                    }
                }
            }
        }
        break;
    }
    case 7:     /* func_003A43D8(standings r3, slot r4, value r5): slot 0 is the group */
        fprintf(stderr, "[league] standings %08X set slot %d = %d lr=%08X\n", (uint32_t)ctx->gpr[3],
                (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5], lr);
        {   /* who asked: return addresses up the guest stack (back chain at +0, saved lr at +0x10) */
            uint32_t sp = (uint32_t)ctx->gpr[1];
            fprintf(stderr, "[league]   called through:");
            for (int i = 0; i < 16 && readable(sp); i++) {
                const uint32_t up = rd32(sp + 4);   /* low word of the 64-bit back chain */
                if (!readable(up) || up <= sp) break;
                fprintf(stderr, " %08X", rd32(up + 0x14));
                sp = up;
            }
            fprintf(stderr, "\n");
        }
        break;
    case 8: {   /* func_00124AC8(tree r3, index r4): node +0 id, +4 teams, +0x10 children, +0x14 child list */
        const uint32_t root = (uint32_t)ctx->gpr[3];
        if (!readable(root)) break;
        fprintf(stderr, "[league] tree %08X lookup %d lr=%08X: root id %d teams %d", root, (int32_t)ctx->gpr[4], lr,
                (int32_t)rd32(root), (int32_t)rd32(root + 4));
        const uint32_t n = rd32(root + 0x10), kids = rd32(root + 0x14);
        for (uint32_t i = 0; i < n && i < 8 && readable(kids); i++) {
            const uint32_t k = rd32(kids + i * 4);
            if (!readable(k)) break;
            fprintf(stderr, " [id %d teams %d:", (int32_t)rd32(k), (int32_t)rd32(k + 4));
            const uint32_t m = rd32(k + 0x10), sub = rd32(k + 0x14);
            for (uint32_t j = 0; j < m && j < 8 && readable(sub); j++) {
                const uint32_t s = rd32(sub + j * 4);
                if (!readable(s)) break;
                fprintf(stderr, " (id %d teams %d kids %d)", (int32_t)rd32(s), (int32_t)rd32(s + 4), (int32_t)rd32(s + 0x10));
            }
            fprintf(stderr, "]");
        }
        fprintf(stderr, "\n");
        break;
    }
    case 9: {   /* func_001260B0(team stats r3): points from the record and the points per result */
        static uint32_t seen[512][3];
        static int count = 0;
        const uint32_t r = (uint32_t)ctx->gpr[3];
        if (!readable(r)) break;
        const int32_t w = (int32_t)rd32(r + 0x2C), t = (int32_t)rd32(r + 0x34), otw = (int32_t)rd32(r + 0x38),
                      otl = (int32_t)rd32(r + 0x3C), sow = (int32_t)rd32(r + 0x40), sol = (int32_t)rd32(r + 0x44);
        const int32_t pw = (int32_t)rd32(r + 0x114), pt = (int32_t)rd32(r + 0x118), pl = (int32_t)rd32(r + 0x11C),
                      po = (int32_t)rd32(r + 0x120);
        const int32_t pts = pw * w + po * (otw + sow) + pl * (otl + sol) + pt * t;
        int i = 0;
        while (i < count && !(seen[i][0] == lr && seen[i][1] == r && seen[i][2] == (uint32_t)pts)) i++;
        if (i < count || count >= 512) break;
        seen[count][0] = lr; seen[count][1] = r; seen[count][2] = (uint32_t)pts; count++;
        fprintf(stderr, "[league] points %d row %08X lr=%08X: w %d t %d otw %d otl %d sow %d sol %d | per win %d tie %d loss %d otwin %d | head %08X %08X %08X %08X\n",
                pts, r, lr, w, t, otw, otl, sow, sol, pw, pt, pl, po, rd32(r), rd32(r + 4), rd32(r + 8), rd32(r + 0xC));
        {   /* who asked: return addresses up the guest stack (back chain at +0, saved lr at +0x10) */
            static int chains = 0, big_chains = 0;
            const bool big = w + otw + sow >= 50;   /* a record with the season's remaining games added */
            if (big ? big_chains < 10 : chains < 5) {
                (big ? big_chains : chains)++;
                uint32_t sp = (uint32_t)ctx->gpr[1];
                fprintf(stderr, "[league]   called through:");
                for (int k = 0; k < 16 && readable(sp); k++) {
                    const uint32_t up = rd32(sp + 4);
                    if (!readable(up) || up <= sp) break;
                    fprintf(stderr, " %08X", rd32(up + 0x14));
                    sp = up;
                }
                fprintf(stderr, "\n");
            }
        }
        fflush(stderr);
        return;   /* no date report: called very often */
    }
    case 10: {  /* func_00276AE4(competition r3): the phase moves on */
        const uint32_t c = (uint32_t)ctx->gpr[3];
        if (readable(c))
            fprintf(stderr, "[league] phase advance: competition %08X (%d/%d) phase %d lr=%08X\n", c,
                    (int32_t)rd32(c + 4), (int32_t)rd32(c + 8), (int32_t)rd32(c + 0x1FC), lr);
        break;
    }
    case 11: {  /* func_0021E468(r3, team r4, roster r5): a team's roster is read from the
                   offline league; the roster of the call before is dumped here, filled */
        static uint32_t last_buf = 0;
        static int last_team = -1, dumps = 0;
        if (last_buf && readable(last_buf) && dumps < 64 && (last_team >= 60 || dumps < 4)) {
            dumps++;
            const int n = (int)rd8(last_buf + 1);
            fprintf(stderr, "[league] offline roster team %d: %d players:", last_team, n);
            for (int i = 0; i < n && i < 0x28; i++)
                fprintf(stderr, " %d", (int)(int16_t)rd16(last_buf + 2 + 2 * i));
            fprintf(stderr, "\n");
        }
        last_team = (int32_t)ctx->gpr[4];
        last_buf = (uint32_t)ctx->gpr[5];
        if (last_team >= 60) {
            fprintf(stderr, "[league] offline roster read: team %d buffer %08X lr=%08X\n", last_team, last_buf, lr);
            log_chain(ctx, 10);
        }
        fflush(stderr);
        return;
    }
    case 15: {  /* func_0021B048: a single game is set up */
        game_count++;
        char b[160];
        snprintf(b, sizeof b, "[league] game setup %d: r3 %08X r4 %08X r5 %08X r6 %08X lr=%08X\n", game_count,
                 (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5], (uint32_t)ctx->gpr[6], lr);
        game_lines += b;
        return;
    }
    case 16: {  /* func_002A1A70(game team r3, r4, r5, r6, r7): a player is added */
        char b[200];
        snprintf(b, sizeof b, "[league]   add player: team %08X r4 %d r5 %d r6 %d (0x%X) r7 %08X lr=%08X\n",
                 (uint32_t)ctx->gpr[3], (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5], (int32_t)ctx->gpr[6],
                 (uint32_t)ctx->gpr[6], (uint32_t)ctx->gpr[7], lr);
        game_lines += b;
        if (game_lines.size() > 60000) game_lines.erase(0, game_lines.find('\n', 30000) + 1);   /* keep the last lines */
        return;
    }
    case 18:    /* func_00F41790 at 0x00F4299C: end of a period advance, date check (r31 1 = passed) */
        fprintf(stderr, "[league] tick end: date check r31 %d, built %d (sp+0x94), stored %d (r5), sp+0x84 %d, sp+0x98 %d\n",
                (int32_t)ctx->gpr[31], (int32_t)rd32((uint32_t)ctx->gpr[1] + 0x94), (int32_t)ctx->gpr[5],
                (int32_t)rd32((uint32_t)ctx->gpr[1] + 0x84), (int32_t)rd32((uint32_t)ctx->gpr[1] + 0x98));
        log_chain(ctx, 6);
        fflush(stderr);
        return;
    case 19:    /* func_00F41790 after func_00E76D00: nonzero = passed */
    case 20:    /* func_00F41790 after func_00EB34D0 (states/update): nonzero = passed */
        fprintf(stderr, "[league] tick end: %s returned %d\n", which == 19 ? "func_00E76D00" : "func_00EB34D0 (states/update)",
                (int32_t)ctx->gpr[3]);
        fflush(stderr);
        return;
    case 21:    /* func_00F41790 before 0x00F4299C: a step of the end of a period advance returned (lr = return address) */
        fprintf(stderr, "[league] tick end step lr=%08X r3=%d\n", lr, (int32_t)ctx->gpr[3]);
        fflush(stderr);
        return;
    case 24: {  /* after each call in func_0029FAE4 / func_00392854 / func_00F40D90: which step of the period tasks returned what */
        fprintf(stderr, "[league] task step lr=%08X r3=%d\n", lr, (int32_t)ctx->gpr[3]);
        fflush(stderr);
        return;
    }
    case 26:    /* func_0170E6AC after the ResponseError check (0x0170EAC0): nonzero = the reply carried "ResponseError:" */
    case 27:    /* func_0170E6AC after sending (0x0170EA94): nonzero = the request did not go out (error 2) */
    case 28: {  /* func_0170E6AC after parsing the reply (0x0170EB3C): sp+0x70 nonzero = the reply was not understood */
        const uint32_t sp = (uint32_t)ctx->gpr[1];
        const int32_t code = which == 28 ? (int32_t)rd32(sp + 0x70) : (int32_t)ctx->gpr[3];
        if (code == 0) return;
        fprintf(stderr, "[league] request step %d failed: code %d, status %d (sp+0x74)\n", which, code, (int32_t)rd32(sp + 0x74));
        {   /* the client's team cache (func_003E60E4 looks a team up there): header words and the team ids it holds */
            const uint32_t cache = rd32(0x0220805Cu);
            if (readable(cache)) {
                fprintf(stderr, "[league]   team cache %08X:", cache);
                for (uint32_t o = 0; o < 0x30; o += 4) fprintf(stderr, " +%02X=%08X", o, rd32(cache + o));
                const int32_t n = (int32_t)rd32(cache + 0x1C);
                const uint32_t arr = rd32(cache + 0x18);
                fprintf(stderr, "\n[league]   team ids:");
                for (int32_t i = 0; i < n && i < 200 && readable(arr + i * 0xC8); i++) fprintf(stderr, " %d", (int)rd8(arr + i * 0xC8 + 8));
                fprintf(stderr, "\n");
            }
        }
        const uint32_t bufs[3] = {(uint32_t)rd32(sp + 0x964), (uint32_t)ctx->gpr[24], (uint32_t)ctx->gpr[25]};
        for (int b = 0; b < 3; b++) {
            fprintf(stderr, "[league]   buffer %d:", b);
            for (uint32_t i = 0; i < 300 && readable(bufs[b] + i); i++) {
                const uint8_t c = rd8(bufs[b] + i);
                if (c == 0) break;
                fputc(c >= 32 && c < 127 ? c : '.', stderr);
            }
            fputc('\n', stderr);
        }
        fflush(stderr);
        return;
    }
    case 50: {  /* entry of func_00E8DE5C(this, out): the team selection list of a new online league is fetched (this+0x14 ready, +0x18 records of 0x94 bytes) */
        static int calls = 0;
        if (++calls > 12) return;
        const uint32_t t = (uint32_t)ctx->gpr[3];
        fprintf(stderr, "[league] team selection list read: this=%08X ready=%d records=%d lr=%08X\n", t, rd8(t + 0x14),
                (int32_t)(rd32(t + 0x1C) - rd32(t + 0x18)) / 0x94, lr);
        log_chain(ctx, 6);
        fflush(stderr);
        return;
    }
    case 51: case 52: case 53: case 54: case 55: case 56: case 57: {  /* entries of func_00E8CDEC, func_00E41BBC, func_00E41CCC, func_00E41D2C, func_00E8D46C, func_00EE7D80, func_00EE262C: candidates around the team selection */
        static int calls[7];
        if (++calls[which - 51] > 6) return;
        fprintf(stderr, "[league] team selection probe %d: r3=%08X r4=%08X r5=%08X lr=%08X\n", which, (uint32_t)ctx->gpr[3],
                (uint32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5], lr);
        log_chain(ctx, 6);
        fflush(stderr);
        return;
    }
    case 31: {  /* entry of func_003C5150(this): one online draft pick; this+0x190 team draft lists, this+0x180 the fallback ranking */
        static int calls = 0;
        if (++calls > 6) return;
        const uint32_t t = (uint32_t)ctx->gpr[3];
        const uint32_t rk = rd32(0x022030F4u);
        fprintf(stderr, "[league] draft pick %d: this=%08X +130=%d +148=%d +14C=%d +150=%d lists(+190..+194)=%d fallback(+180..+184)=%d rookies=%d\n",
                calls, t, (int32_t)rd32(t + 0x130), (int32_t)rd32(t + 0x148), (int32_t)rd32(t + 0x14C), (int32_t)rd32(t + 0x150),
                (int32_t)(rd32(t + 0x194) - rd32(t + 0x190)) / 12, (int32_t)(rd32(t + 0x184) - rd32(t + 0x180)) / 12,
                readable(rk) ? (int)(int16_t)rd16(rk + 0xD28) : -1);
        fflush(stderr);
        return;
    }
    case 30:    /* entry of func_00282B30(r3, r4, r5): every competition is set to phase 9, the league is complete */
        fprintf(stderr, "[league] league complete: func_00282B30 r3=%08X r4=%d r5=%d lr=%08X\n",
                (uint32_t)ctx->gpr[3], (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5], lr);
        log_chain(ctx, 16);
        fflush(stderr);
        return;
    case 29: {  /* entry of func_0012F774: TeamUpdate reply callback, looks the sent team up in the team cache by byte +0xA */
        const uint32_t rec = rd32((uint32_t)ctx->gpr[3] + 4);
        fprintf(stderr, "[league] team update callback: record %08X key(+0xA) %d bytes", rec, readable(rec) ? (int)rd8(rec + 0xA) : -1);
        for (uint32_t i = 0; i < 16 && readable(rec + i); i++) fprintf(stderr, " %02X", rd8(rec + i));
        fputc('\n', stderr);
        fflush(stderr);
        return;
    }
    case 25: {  /* entry of func_00F36FF4: it clears the online flag 0x02266C4C (no more requests, "EA server not available") */
        /* func_00EFB6C0 (invite accepted) gets here when the game session [0x0222FF14] is 0 or the
         * mode object's sub-mode (+8) is 1, 5 or 6: the line shows which held */
        const uint32_t mode = rd32(0x021C0324u);
        fprintf(stderr, "[league] online flag cleared by func_00F36FF4: r3=%08X r4=%d r5=%d lr=%08X session %08X mode %d sub %d\n",
                (uint32_t)ctx->gpr[3], (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5], lr, rd32(0x0222FF14u),
                readable(mode) ? (int32_t)rd32(mode) : -1, readable(mode) ? (int32_t)rd32(mode + 8) : -1);
        log_chain(ctx, 16);
        return;
    }
    case 22:    /* func_00E6CB4C(cache r3, on r4): the client's game cache is switched on/off (count +0x168, on +0x154) */
        fprintf(stderr, "[league] game cache %08X %s: count %d on %d range %d..%d lr=%08X\n", (uint32_t)ctx->gpr[3],
                (ctx->gpr[4] & 0xFF) ? "on" : "off", (int32_t)rd32((uint32_t)ctx->gpr[3] + 0x168), (int)rd8((uint32_t)ctx->gpr[3] + 0x154),
                (int32_t)rd32((uint32_t)ctx->gpr[3] + 0x32C), (int32_t)rd32((uint32_t)ctx->gpr[3] + 0x330), lr);
        fflush(stderr);
        return;
    case 23: {  /* func_00E6D9B4 returns: 1 = the query was answered from the game cache, no request */
        static int s_hits = 0;
        if ((int32_t)ctx->gpr[3] != 0 && ++s_hits > 40) return;
        fprintf(stderr, "[league] game cache lookup -> %d (r27 %08X on %d) lr=%08X\n", (int32_t)ctx->gpr[3],
                (uint32_t)ctx->gpr[27], readable((uint32_t)ctx->gpr[27]) ? (int)rd8((uint32_t)ctx->gpr[27] + 0x154) : -1, (uint32_t)ctx->gpr[0]);
        fflush(stderr);
        return;
    }
    case 40:    /* func_00F1C448 after strcmp: online roster check, server CRC (r31) vs local version (r29) */
    case 42:    /* func_00F1C5E0 entry: tuner check of tuner index r4 (the i of OSDK_CUSTOMDATAFILE_VERSION_i) */
        tuner_index = (int32_t)(uint32_t)ctx->gpr[4];
        return;
    case 41: {  /* func_00F5D834 before strcmp: tuner check, local "%llu" CRC (r3) vs server VERSION (r4) */
        const uint32_t a = (uint32_t)ctx->gpr[which == 40 ? 31 : 3];
        const uint32_t b = (uint32_t)ctx->gpr[which == 40 ? 29 : 4];
        char sa[80] = "", sb[80] = "";
        for (int i = 0; i < 79 && readable(a + i) && rd8(a + i); i++) sa[i] = (char)rd8(a + i), sa[i + 1] = 0;
        for (int i = 0; i < 79 && readable(b + i) && rd8(b + i); i++) sb[i] = (char)rd8(b + i), sb[i + 1] = 0;
        if (which == 40)
            fprintf(stderr, "[online] roster check: server CRC \"%s\" local version \"%s\" -> %s\n", sa, sb,
                    (int32_t)ctx->gpr[3] == 0 ? "match" : "differs");
        else
            fprintf(stderr, "[online] tuner check %d: local \"%s\" server VERSION \"%s\"\n", tuner_index, sa, sb);
        fflush(stderr);
        return;
    }
    case 17: {  /* func_00218774 after func_001BA864: the roster check before a game */
        static int s_n = 0;
        const int32_t team = (int32_t)(uint32_t)ctx->gpr[30];
        if (team < 60 && s_n >= 8) return;
        if (team < 60) s_n++;
        fprintf(stderr, "[league] roster check team %d: r24 %d r23 %d (>=18) r25 %d r26 %d (>=2) r27 %d (==0) state %d (5/6 ok) fixer byte %d\n",
                team, (int32_t)ctx->gpr[24], (int32_t)ctx->gpr[23], (int32_t)ctx->gpr[25], (int32_t)ctx->gpr[26],
                (int32_t)ctx->gpr[27], (int32_t)ctx->gpr[3], (int)rd8(0x0240BD24));
        fflush(stderr);
        return;
    }
    case 12: {  /* func_003E49F4(cache r3, arena r4, record r5) */
        const uint32_t cache = (uint32_t)ctx->gpr[3], rec = (uint32_t)ctx->gpr[5];
        fprintf(stderr, "[league] arena store: cache %08X count %d, arena %d, record %08X id %d lr=%08X\n",
                cache, readable(cache) ? (int32_t)rd32(cache + 0x24) : -1, (int32_t)ctx->gpr[4], rec,
                readable(rec) ? (int)rd8(rec) : -1, lr);
        fflush(stderr);
        return;
    }
    case 13: {  /* func_003E48D8(cache r3, arena r4) */
        const uint32_t cache = (uint32_t)ctx->gpr[3];
        const int arena = (int32_t)ctx->gpr[4];
        if (arena < 30 || !readable(cache)) return;
        if (!game_lines.empty()) { fputs(game_lines.c_str(), stderr); game_lines.clear(); }
        const int n = (int32_t)rd32(cache + 0x24);
        const uint32_t recs = rd32(cache + 0x20);
        fprintf(stderr, "[league] arena lookup %d: cache %08X count %d ids:", arena, cache, n);
        for (int i = 0; i < n && i < 64 && readable(recs); i++)
            fprintf(stderr, " %d", (int)rd8(recs + 0x7C * i));
        fprintf(stderr, " lr=%08X\n", lr);
        log_chain(ctx, 8);
        fflush(stderr);
        return;
    }
    case 14: {  /* func_0020E2D0(request r3, reply r4) */
        const uint32_t req = (uint32_t)ctx->gpr[3], reply = (uint32_t)ctx->gpr[4];
        const uint32_t b = readable(reply) ? rd32(reply + 0x18) : 0, e = readable(reply) ? rd32(reply + 0x1C) : 0;
        fprintf(stderr, "[league] arena reply: request %08X arena %d, records %08X..%08X (%d), first id %d lr=%08X\n",
                req, readable(req) ? (int32_t)rd32(req + 4) : -1, b, e, b && e >= b ? (int)((e - b) / 0x7C) : -1,
                readable(b) && e > b ? (int)rd8(b) : -1, lr);
        fflush(stderr);
        return;
    }
    default:
        break;
    }
    report_date(lr);
    fflush(stderr);
}
