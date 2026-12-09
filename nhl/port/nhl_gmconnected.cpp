/* [NHL local patch GMC] GM Connected with a self-hosted server: what the client needs to stay in
 * the league ("MUD" in the game's code). One switch, NHL_GM_CONNECTED ([game] gm_connected,
 * default on; 0 = the game as shipped).
 *
 * 1. Back to the league hub after an online league game. After the game the native side sends
 *    the ION event LoadingComplete "DYNASTY" (func_00146658); the flow script
 *    (fe/ion/game/pods/flowcontrolhandlers.big part 0, HandleLoadingComplete) answers it for the
 *    flow states MUD_OTP_GAME, MUD_ONLINE_H2H_GAME and MUD_OFFLINE_GAME with
 *        __enterMudHub(flowState == MUD_OFFLINE_GAME)
 *    and __enterMudHub opens the hub only when IsAnyLoggedIntoEA && !IsMUDDisconnected &&
 *    isOfflineMudGame, else the main menu. So every head-to-head league game ended in the main
 *    menu. The script is changed as the game unpacks it (nhl_refpack_inplace, nhl_hle.cpp): the
 *    argument becomes true, 11 bytes, same length:
 *        PushReg r4, PushReg r2, GetNamedMember Notification, eState, MUD_OFFLINE_GAME, Equals2
 *     -> PushTrue, 5 x (Dup, Pop)
 *    The flow state is the script's own (commonloader ScreenFlowManager.m_flowState), so this
 *    cannot be done from native code.
 *
 * 2. The invited player stays in the league. Accepting an invite runs the league's invite
 *    listener func_00EFB6C0; when no game is current ([0x0222FF14] == 0, i.e. in the hub) it
 *    calls func_00F36FF4(9, TXT_MUD_ACCEPTED_GAME_LEAVING) at 0x00EFB854: the client leaves the
 *    league (online flag 0x02266C4C = 0, so IsMUDDisconnected is true from then on) while the
 *    invite still opens the league's own game setup (mudinvitegamesetup). After the game the
 *    hub then stays shut for the invitee. The hook skips that one call in league mode; the
 *    invitee is then in the state the inviting player is in (who never leaves).
 *
 * With NHL_LEAGUE_SETUP_TRACE=1 every LoadingComplete event is logged ([gmc] lines). */
#include "ppu_recomp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" uint8_t* vm_base;

static uint32_t rd32(uint32_t a) { const uint8_t* p = vm_base + a; return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

extern "C" int nhl_gmc_on(void)
{
    static int s_on = -1;
    if (s_on < 0) { const char* e = getenv("NHL_GM_CONNECTED"); s_on = e && *e == '0' ? 0 : 1; }
    return s_on;
}

static int trace_on(void)
{
    static int s_on = -1;
    if (s_on < 0) { const char* e = getenv("NHL_LEAGUE_SETUP_TRACE"); s_on = e && *e == '1' ? 1 : 0; }
    return s_on;
}

/* 1: called by nhl_refpack_inplace for every unpacked stream of this size. */
static const uint32_t kFlowSize = 0x2A23u;   /* flowcontrolhandlers.big part 0, unpacked */
static const uint32_t kFlowAt = 0xA50u;
static const uint8_t kFlowBefore[16] = { 0xB9,0x04, 0xB9,0x02, 0xAF,0x2B, 0xAF,0x2C, 0xAF,0x88, 0x49, 0x5A, 0xB9,0x01, 0xB2,0x8C };
static const uint8_t kFlowAfter[16]  = { 0x73, 0x4C,0x17, 0x4C,0x17, 0x4C,0x17, 0x4C,0x17, 0x4C,0x17, 0x5A, 0xB9,0x01, 0xB2,0x8C };

extern "C" uint32_t nhl_gmc_flow_size(void) { return nhl_gmc_on() ? kFlowSize : 0; }

extern "C" void nhl_gmc_flow_patch(uint8_t* out, uint32_t size, uint32_t dst)
{
    const int hit = size == kFlowSize && memcmp(out + kFlowAt, kFlowBefore, sizeof kFlowBefore) == 0;
    if (hit) memcpy(out + kFlowAt, kFlowAfter, sizeof kFlowAfter);
    static int s_miss = 0;   /* another stream of the same size: say so a few times only */
    if (hit || ++s_miss <= 3)
        fprintf(stderr, "[gmc] stream of 0x%X bytes at 0x%08X: %s\n", size, dst,
                hit ? "flow script patched, online league games return to the hub" : "not the flow script, left as is");
}

/* 2: hook at loc_00EFB848 of func_00EFB6C0, before func_00F36FF4(9). 1 = skip the call. */
extern "C" int nhl_gmc_keep_mud(ppu_context* ctx)
{
    (void)ctx;
    if (!nhl_gmc_on()) return 0;
    const uint32_t mode = rd32(rd32(0x021C0324u));
    if (mode < 0x3E || mode > 0x41) return 0;   /* not in a league mode: as the game does */
    fprintf(stderr, "[gmc] invite accepted in league mode %u: the client stays in the league (leave skipped)\n", mode);
    return 1;
}

/* Probe at the entry of func_00C70004 (sends an ION event: r5 name, r6 argument). */
extern "C" void nhl_gmc_event_probe(ppu_context* ctx)
{
    if (!trace_on() || (uint32_t)ctx->gpr[5] != 0x01A69218u) return;   /* "LoadingComplete" */
    const uint32_t a = (uint32_t)ctx->gpr[6];
    char arg[40] = "(none)";
    if (a) { size_t n = 0; while (n + 1 < sizeof arg && vm_base[a + n]) { arg[n] = (char)vm_base[a + n]; n++; } arg[n] = 0; }
    fprintf(stderr, "[gmc] LoadingComplete \"%s\" (mode %u, online flag %u, lr=%08X)\n",
            arg, rd32(rd32(0x021C0324u)), vm_base[0x02266C4Cu], (uint32_t)ctx->lr);
}
