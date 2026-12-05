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
    default:
        break;
    }
    report_date(lr);
    fflush(stderr);
}
