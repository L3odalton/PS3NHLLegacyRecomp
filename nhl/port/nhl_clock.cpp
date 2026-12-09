/* [NHL local patch OTRT] Regular-season 3-on-3 overtime in real time.
 *
 * The game clock (state block 0x024D2028: +0x1AA seconds left, +0x1AC ticks left in the current
 * second, +0x1B0 period index 0-2, 3 = overtime) loses a second each time the tick counter runs
 * out; func_0139E6D8 then reloads it with func_0139E3B8's result, so a game second lasts that
 * many + 1 match ticks (30 Hz). func_0139E3B8 returns 29 -- real time -- in the last 10 s of a
 * period, the last minute of the third and the last two minutes of overtime, and otherwise a
 * value from the period length setting (game rules +0x48) blended with the special-teams slider.
 * The overtime length comes from func_0139E254: 5 minutes when the game's tie-break rule (game
 * rules +0x24, names in the ELF's table at 0x021C98F4: ContinuousOT, Shootout, OT3ThenShootout,
 * 5MinThenShootout, SingleOt4on4, SingleOt5on5, NoOvertime) is 2..5 (or 9), else 20.
 *
 * NHL_OT_REALTIME=1 ([game] ot_realtime = 1): during overtime under rule 2, OT3ThenShootout --
 * the five-minute 3-on-3 overtime of a regular season, and only that -- every game second lasts
 * 30 ticks, so the overtime clock runs in real time. Other rules (4-on-4, 5-on-5, the old
 * five-minute overtime, continuous playoff overtime) and the periods are left alone.
 * Both machines of an online game must have the same setting: each runs its own clock. */
#include "ppu_recomp.h"
#include <stdlib.h>

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
#define DRAIN_TRAMPOLINE(ctx) do { \
    while (g_trampoline_fn) { \
        void(*_tf)(void*) = g_trampoline_fn; \
        g_trampoline_fn = 0; \
        _tf((void*)(ctx)); \
    } \
} while(0)

extern "C" uint8_t* vm_base;

static uint32_t rd32(uint32_t a) { const uint8_t* p = vm_base + a; return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static const uint32_t kClockState = 0x024D2028u;      /* +0x1B0 period index */
static const int kOvertimePeriod = 3;
static const int kRuleOT3ThenShootout = 2;
static const int kRealTimeTicks = 29;                  /* the game's own real-time value */

extern "C" int nhl_ot_realtime_on(void)
{
    static int s_on = -1;
    if (s_on < 0) { const char* e = getenv("NHL_OT_REALTIME"); s_on = e && *e == '1' ? 1 : 0; }
    return s_on;
}

/* Called at the top of func_0139E3B8: returns 1 with r3 = 29 when the clock should run in real
 * time, 0 to let the game decide. The game-rules object is found as func_0139E254 finds it. */
extern "C" int nhl_ot_realtime(ppu_context* ctx)
{
    if ((int32_t)rd32(kClockState + 0x1B0) != kOvertimePeriod) return 0;
    const uint64_t lr = ctx->lr, r3 = ctx->gpr[3];
    ctx->lr = 0x0139E3B8;                              /* return address only, as at a call site */
    func_013DEAA8(ctx); DRAIN_TRAMPOLINE(ctx);
    uint32_t rules = (int32_t)ctx->gpr[3] != 0 ? rd32(0x024D9C2Cu) : 0;
    ctx->lr = lr;
    ctx->gpr[3] = r3;
    if (rules == 0) {
        const uint32_t session = rd32(0x0222FF14u);
        if (session) rules = rd32(session + 4);
    }
    if (rules == 0 || (int32_t)rd32(rules + 0x24) != kRuleOT3ThenShootout) return 0;
    ctx->gpr[3] = kRealTimeTicks;
    return 1;
}
