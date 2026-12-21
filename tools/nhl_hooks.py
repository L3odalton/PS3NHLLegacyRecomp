"""Re-applies the port's hand hooks to freshly lifted code in nhl/port/recompiled.

A relift (ppu_lifter.py) regenerates every ppu_recomp_*.cpp and drops anything added by hand.
This script puts the hooks the port depends on back, anchored on function/label names (which
come from guest addresses, so they survive a relift with a different chunking). Idempotent:
a hook whose marker is already present is skipped.

    python nhl_hooks.py            apply missing hooks
    python nhl_hooks.py --check    report only; exit 1 if any hook is missing

Hooks:
  VP6BRIDGE   func_00D79E90 exit -> nhl_vp6_publish (nhl_vp6_bridge.cpp): host-decoded movie
              frame over the guest's planes. Without it the movies show block corruption.
  (APTEXTFILL, the #35 type-2 fill tag, was REMOVED 11-01 by #303: it overwrote the fill's
   colour-transform add term, which carries the team-colour bars and the dark text-panel box.)
  HEAPSLACK   func_00C9DEC8 entry -> nhl_heap_slack (nhl_hle.cpp): pads large allocations so
              the game's own 24-28 byte overrun on uncompressed mod logos (LOCAL_PATCHES #237)
              does not corrupt the next heap chunk. Without it modded logos hang the game.
  REFPACK     func_016040E0 entry -> nhl_refpack_inplace (nhl_hle.cpp): in-place RefPack
              streams decoded on the host from a copy of the source, output capped
              (LOCAL_PATCHES #238). Mod streams that are not in-place safe overran the buffer.
  STEPS       func_014C80F4 entry: counts sim steps for [HZ] (LOCAL_PATCHES #269).
  STEPPACE    func_014C8078 (steps granted per main-loop pass) and func_014C80F4 (step end): NHL_STEP_PACE
              switch, holds back the step that follows an overlong one (boot_main.cpp nhl_step_pace).
  EDGE        lifted SPU program 01DBF980: Edge job recon (LOCAL_PATCHES #268).
  NOCROWD     func_0156905C / func_0145AD30 entry: NHL_NO_CROWD switch (LOCAL_PATCHES #294).
  SAVEBACK    func_00FBBF18 entry: back out of the save list without the failed-load dialog
              (LOCAL_PATCHES #296).
  SKIPINTRO   func_00FB4804 (FlowBoot::Start): NHL_SKIP_INTRO switch, beq at 0x00FB4834 always
              taken (LOCAL_PATCHES #297; the data byte is written in boot_main.cpp).

  LEAGUES     the more-leagues / more-teams / team-pack / pack-Season hooks (LOCAL_PATCHES #332-#335) and the
              jersey-name / team-text wrappers (#338, #339): 55 functions, data in nhl_hooks_data.py (written by
              nhl_hooks_gen.py). A 'wrap' entry renames the lifted function static func_X_game and puts the
              hand-written func_X before it. Each edit is applied only to
              a function whose text has the md5 the lift leaves, so these hooks need nhl_t32_extract.py to have
              run first (the 32-team switch lines are part of that text; 4 entries patch the 32-team copies in
              nhl/port/nhl_t32_funcs.cpp). Also copies nhl/port/handwritten/nhl_tid.h into recompiled/.

After a relift, also run nhl_ppu_flags.py over recompiled/ppu_recomp_*.cpp (#272) and put back
ppu_recomp.h's hand-written memory paths (#147, #261, #271); then the 32-team lift + nhl_t32_extract.py
(BUILDING.md), then this script.
"""
import hashlib
import re
import shutil
import glob
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
RECOMP = os.environ.get("NHL_RECOMP_DIR") or os.path.join(HERE, "..", "nhl", "port", "recompiled")

# Each hook: a marker that proves it is applied, the function it lives in, and a list of
# (anchor line, text inserted after it | text inserted before it) edits within that function.
HOOKS = [
    {
        "name": "VP6BRIDGE",
        "marker": "[NHL-VP6BRIDGE]",
        "func": "void func_00D79E90(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_vp6_publish(uint32_t, uint32_t, uint32_t);   /* [NHL-VP6BRIDGE] */',
        "edits": [
            ("void func_00D79E90(ppu_context* ctx) {",
             "        const uint32_t _nhl_desc = (uint32_t)ctx->gpr[9], _nhl_w = (uint32_t)ctx->gpr[6], _nhl_h = (uint32_t)ctx->gpr[7];   /* [NHL-VP6BRIDGE] hand-added */"),
            ("loc_00D7A060:",
             "        nhl_vp6_publish(_nhl_desc, _nhl_w, _nhl_h);   /* [NHL-VP6BRIDGE] hand-added: host-decoded frame over the guest's */"),
        ],
    },
    {
        "name": "HEAPSLACK",
        "marker": "[NHL-HEAPSLACK]",
        "func": "void func_00C9DEC8(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_heap_slack(ppu_context* ctx);   /* [NHL-HEAPSLACK] */',
        "edits": [
            ("void func_00C9DEC8(ppu_context* ctx) {",
             "        nhl_heap_slack(ctx);   /* [NHL-HEAPSLACK] hand-added: pad large requests (r4 = size), LOCAL_PATCHES #237 */"),
        ],
    },
    {
        "name": "REFPACK",
        "marker": "[NHL-REFPACK]",
        "func": "void func_016040E0(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_refpack_inplace(ppu_context* ctx);   /* [NHL-REFPACK] */',
        "edits": [
            ("void func_016040E0(ppu_context* ctx) {",
             "        if (nhl_refpack_inplace(ctx)) return;   /* [NHL-REFPACK] hand-added: host decode of in-place RefPack streams, LOCAL_PATCHES #238 */"),
        ],
    },
    {
        "name": "STEPS",
        "marker": "[NHL-STEPS]",
        "func": "void func_014C80F4(ppu_context* ctx) {",
        "before_func": 'extern "C" volatile long long g_game_steps;   /* [NHL-STEPS] */',
        "edits": [
            ("void func_014C80F4(ppu_context* ctx) {",
             "        __atomic_fetch_add(&g_game_steps, 1, __ATOMIC_RELAXED);   /* [NHL-STEPS] hand-added: end of one sim step in func_000148F0's loop, LOCAL_PATCHES #269 */"),
        ],
    },
    {
        "name": "STEPPACE",
        "marker": "[NHL-STEPPACE]",
        "func": "void func_014C8078(ppu_context* ctx) {",
        "before_func": 'extern "C" uint32_t nhl_step_pace(uint32_t sched, uint32_t n);   /* [NHL-STEPPACE] */',
        "edits": [
            ("loc_014C80C0:",
             "        ctx->gpr[3] = nhl_step_pace((uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[3]);   /* [NHL-STEPPACE] hand-added: NHL_STEP_PACE may hold back the step that follows an overlong one (boot_main.cpp) */"),
        ],
    },
    {
        "name": "STEPPACE-END",
        "marker": "[NHL-STEPPACE]",
        "func": "void func_014C80F4(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_step_end(void);   /* [NHL-STEPPACE] */',
        "edits": [
            ("void func_014C80F4(ppu_context* ctx) {",
             "        nhl_step_end();   /* [NHL-STEPPACE] hand-added: end time of a sim step, for nhl_step_pace */"),
        ],
    },
    {
        "name": "NOCROWD-CULL",
        "marker": "[NHL-NOCROWD]",
        "func": "void func_0156905C(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_no_crowd(int);   /* [NHL-NOCROWD] */',
        "edits": [
            ("void func_0156905C(ppu_context* ctx) {",
             "        if (nhl_no_crowd(1)) return;   /* [NHL-NOCROWD] hand-added: no cull job, zero visible fans, the draw loops find empty pools, LOCAL_PATCHES #294 */"),
        ],
    },
    {
        "name": "NOCROWD-ANIM",
        "marker": "[NHL-NOCROWD]",
        "func": "void func_0145AD30(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_no_crowd(int);   /* [NHL-NOCROWD] */',
        "edits": [
            ("void func_0145AD30(ppu_context* ctx) {",
             "        if (nhl_no_crowd(2)) return;   /* [NHL-NOCROWD] hand-added: UpdateCrowdJob body, crowd rigs stop animating, LOCAL_PATCHES #294 */"),
        ],
    },
    {
        "name": "SAVEBACK",
        "marker": "[NHL-SAVEBACK]",
        "func": "void func_00FBBF18(ppu_context* ctx) {",
        "before_func": 'extern "C" int cellSaveData_take_list_back(void);   /* [NHL-SAVEBACK] */',
        "edits": [
            ("void func_00FBBF18(ppu_context* ctx) {",
             "        if (cellSaveData_take_list_back() && (int32_t)vm_read32(ctx->gpr[3] + 0x28) == 1) { vm_write32(vm_read32(vm_read32(ctx->gpr[3] + 0x18) + 0x4C) + 0x10, 1); vm_write32(ctx->gpr[3] + 0x20, 1); return; }   /* [NHL-SAVEBACK] hand-added: backed out of the save list: answer Cancel (button 1) to the failed-load dialog without opening it, func_00FAF848 polls it next update, LOCAL_PATCHES #296 */"),
        ],
    },
    {
        "name": "SKIPINTRO",
        "marker": "[NHL-SKIPINTRO]",
        "func": "void func_00FB4804(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_skip_intro(void);   /* [NHL-SKIPINTRO] */',
        "edits": [
            ("ctx->gpr[3] = vm_read8(ctx->gpr[3] + 0x63);",
             "        if (nhl_skip_intro()) goto loc_00FB4858;   /* [NHL-SKIPINTRO] hand-added: FlowBoot::Start's beq at 0x00FB4834 always taken (step 2, no autosave notice), Puck Peak's intro skip, LOCAL_PATCHES #297 */"),
        ],
    },
]

# Online all-star game (nhl_online.cpp): no organisation roster check for the all-star teams 60/61, which own no
# players; the fixer it would start writes through the missing farm-club roster brain.
HOOKS += [
    {
        "name": "ALLSTAR-ROSTER",
        "marker": "[NHL-ALLSTAR]",
        "func": "void func_00218774(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_online_skip_roster_check(uint32_t team);   /* [NHL-ALLSTAR] */',
        "edits": [
            ("void func_00218774(ppu_context* ctx) {",
             "        if (nhl_online_skip_roster_check((uint32_t)ctx->gpr[4])) return;   /* [NHL-ALLSTAR] hand-added: online all-star teams own no players, nhl_online.cpp */"),
        ],
    },
]

# Online play (nhl_roster_update.cpp): the roster check before a game, and the server's roster file loaded.
HOOKS += [
    {
        "name": "ROSTER-CHECK",
        "marker": "[NHL-ROSTERCHECK]",
        "func": "void func_00F1C448(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_roster_update_check(ppu_context* ctx);   /* [NHL-ROSTERCHECK] */',
        "edits": [
            ("void func_00F1C448(ppu_context* ctx) {",
             "        nhl_roster_update_check(ctx);   /* [NHL-ROSTERCHECK] hand-added: nhl_roster_update.cpp */"),
        ],
    },
    {
        "name": "ROSTER-UPDATE",
        "marker": "[NHL-ROSTERUPDATE]",
        "func": "void func_00F1C31C(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_roster_update_apply(ppu_context* ctx);   /* [NHL-ROSTERUPDATE] */',
        "edits": [
            ("void func_00F1C31C(ppu_context* ctx) {",
             "        if (nhl_roster_update_apply(ctx)) return;   /* [NHL-ROSTERUPDATE] hand-added: nhl_roster_update.cpp */"),
        ],
    },
]

# Online leagues (nhl_groups.cpp): a league's season comes from its server, not from the player's mod. Every league,
# online or not, is loaded through this function, once per tier.
HOOKS += [
    {
        "name": "LEAGUE-SEASON",
        "marker": "[NHL-SEASON]",
        "func": "void func_00272BD4(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_t32_league_season(ppu_context* ctx);   /* [NHL-SEASON] */',
        "edits": [
            ("ctx->gpr[31] = vm_read32(ctx->gpr[31] + -0x6674);",
             "        nhl_t32_league_season(ctx);   /* [NHL-SEASON] hand-added: the league's own season, nhl_groups.cpp */"),
        ],
    },
]

# Period advance: after the last game of a job the client looks up one game more and finds none; the record it
# then uses is uninitialised stack, both teams read as -16 (also -15, -24, -1 seen). The stock game asked the
# server for that team, got nothing and went on. With 32 teams func_0028B9D0 went on to simulate it: no player
# on either side, and the pick loop of func_001528EC never ends (seen when the all-star game was the job's last
# game). A game whose team ids are negative is left out.
HOOKS += [
    {
        "name": "ADVANCE-NO-TEAM-GAME",
        "marker": "[NHL-GMC32]",
        "func": "void func_0028B9D0(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on; extern "C" void nhl_gmc_no_team_game(int home, int away);   /* [NHL-GMC32] */',
        "edits": [
            ("ctx->gpr[26] = vm_read16(ctx->gpr[26] + 0x4);",
             "        if (nhl_t32_on && ((int16_t)ctx->gpr[25] < 0 || (int16_t)ctx->gpr[26] < 0)) { nhl_gmc_no_team_game((int16_t)ctx->gpr[25], (int16_t)ctx->gpr[26]); goto loc_0028BBF8; }   /* [NHL-GMC32] hand-added: no game without teams */"),
        ],
    },
]

# Entry draft with 32 teams: func_00E71B1C asks the server for the draft list of every team (draftlist/list),
# teams 0..29 only; teams 30 and 31 would draft from no list. The loop runs to 32.
HOOKS += [
    {
        "name": "DRAFTLIST-32",
        "marker": "[NHL-GMC32]",
        "func": "void func_00E71B1C(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on;   /* [NHL-GMC32] */',
        "edits": [
            ("loc_00E71BA0:",
             "        if (nhl_t32_on && (int32_t)ctx->gpr[26] >= 0x1E && (int32_t)ctx->gpr[26] < 0x20) goto loc_00E71BA0_t32;   /* [NHL-GMC32] hand-added: 32 teams */"),
            ("if (!((int64_t)((int32_t)ctx->gpr[26]) < (int64_t)((int64_t)0x1E))) goto loc_00E71CB8;",
             "loc_00E71BA0_t32:;   /* [NHL-GMC32] hand-added */"),
        ],
    },
]

# Online league with 32 teams: the player cache keeps one "loaded" byte per team at cache+0x38, 31 of them (team -1
# and the NHL teams 0-29). The loop that loads every team's players on entering a league (func_002492B0, scan
# func_003E652C) therefore never loaded the teams 30 and 31; their organisation rosters were then built from the
# few cached players (farm and prospects), and the client wrote those rosters to the server. The cache gets room
# for 33 bytes (0x58 -> 0x60), the constructor clears them and the scan covers them.
HOOKS += [
    {
        "name": "PLAYERCACHE-32-ALLOC",
        "marker": "[NHL-GMC32]",
        "func": "void func_003DEFA0(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on;   /* [NHL-GMC32] */',
        "edits": [
            ("ctx->gpr[3] = (int64_t)(int32_t)(0x58);",
             "        if (nhl_t32_on) ctx->gpr[3] = (int64_t)(int32_t)(0x60);   /* [NHL-GMC32] hand-added: room for the loaded bytes of teams 30 and 31 */"),
        ],
    },
    {
        "name": "PLAYERCACHE-32-ALLOC2",
        "marker": "[NHL-GMC32]",
        "func": "void func_003DF020(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on;   /* [NHL-GMC32] */',
        "edits": [
            ("ctx->gpr[3] = (int64_t)(int32_t)(0x58);",
             "        if (nhl_t32_on) ctx->gpr[3] = (int64_t)(int32_t)(0x60);   /* [NHL-GMC32] hand-added: room for the loaded bytes of teams 30 and 31 */"),
        ],
    },
    {
        "name": "PLAYERCACHE-32-CLEAR",
        "marker": "[NHL-GMC32]",
        "func": "void func_003DED34(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on;   /* [NHL-GMC32] */',
        "edits": [
            ("ctx->gpr[3] = (int64_t)(int32_t)(0x1F);",
             "        if (nhl_t32_on) ctx->gpr[3] = (int64_t)(int32_t)(0x21);   /* [NHL-GMC32] hand-added: clear 33 loaded bytes */"),
        ],
    },
    {
        "name": "PLAYERCACHE-32-SCAN",
        "marker": "[NHL-GMC32]",
        "func": "void func_003E652C(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on;   /* [NHL-GMC32] */',
        "edits": [
            ("if (((int64_t)((int32_t)ctx->gpr[6]) < (int64_t)((int64_t)0x1F))) goto loc_003E6538;",
             "        if (nhl_t32_on && (int32_t)ctx->gpr[6] < 0x21) goto loc_003E6538;   /* [NHL-GMC32] hand-added: teams 30 and 31 */"),
        ],
    },
]

# Period advance with 32 teams: the progress text "<X> of <N>" (func_00F3D184, the 32-team copy runs its loop to
# 32) still got 30 as N.
HOOKS += [
    {
        "name": "ADVANCE-PROGRESS-TOTAL",
        "marker": "[NHL-GMC32]",
        "func": "void func_00F3D184_t32(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[6] = (int64_t)(int32_t)(0x1E);",
             "        ctx->gpr[6] = (int64_t)(int32_t)(0x20);   /* [NHL-GMC32] hand-added: 32 as the total of the progress text */"),
        ],
    },
]

# GM Connected, team selection of a new league: the model's constructor (func_00E8EA90) builds the vector that maps
# a position of the selection to a team id (this+0x244): 0, 2..29, 1. With 32 teams the positions 30 and 31 read
# past its end and the selection showed the 30 old teams only. The loop runs to 31 and the vector gets the same
# order as the list of func_00E8E1F0 (nhl_gmc_team_order, nhl_online.cpp).
HOOKS += [
    {
        "name": "GMC-SELECTMAP",
        "marker": "[NHL-GMC32]",
        "func": "void func_00E8EA90(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on; extern "C" void nhl_gmc_team_order(uint32_t list);   /* [NHL-GMC32] */',
        "edits": [
            ("loc_00E8EBB0:",
             "        if (nhl_t32_on && (int32_t)ctx->gpr[28] < 0x1F) goto loc_00E8EB68;   /* [NHL-GMC32] hand-added: ids up to 31 */"),
            ("loc_00E8EBFC:",
             "        nhl_gmc_team_order(vm_read32(ctx->gpr[31] + 0x244));   /* [NHL-GMC32] hand-added: the selection order of 32 teams, nhl_online.cpp */"),
        ],
    },
]

# GM Connected, team selection of a new league (nhl_online.cpp): the panel (func_00EE36A4, event 7) fetches the
# list of selectable teams into this+0x7C, but pages through as many entries as the game's own database has NHL
# teams (this+0x88, set in func_00EE2304). The count follows the list.
HOOKS += [
    {
        "name": "GMC-SELECTCOUNT",
        "marker": "[NHL-GMC32]",
        "func": "void func_00EE36A4(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_gmc_select_count(uint32_t panel);   /* [NHL-GMC32] */',
        "edits": [
            ("ctx->lr = 0x00EE3744; func_004F7308(ctx); DRAIN_TRAMPOLINE(ctx);",
             "        nhl_gmc_select_count((uint32_t)ctx->gpr[31]);   /* [NHL-GMC32] hand-added: as many entries as the list holds, nhl_online.cpp */"),
        ],
    },
]

# League set-up trace, team selection of a new online league: who builds and who reads the selection list.
HOOKS += [
    {
        "name": "LEAGUETRACE-%d" % which,
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void %s(ppu_context* ctx) {" % func,
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("void %s(ppu_context* ctx) {" % func,
             "        nhl_league_setup_trace(ctx, %d);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */" % which),
        ],
    }
    for which, func in ((50, "func_00E8DE5C"), (51, "func_00E8CDEC"), (52, "func_00E41BBC"), (53, "func_00E41CCC"),
                        (54, "func_00E41D2C"), (55, "func_00E8D46C"), (56, "func_00EE7D80"), (57, "func_00EE262C"))
]

# GM Connected, creating a league with 32 teams (nhl_online.cpp): func_00E8E1F0 builds the id list of the
# template's team/info request (0, 2..29, 1, then 30..59) and the team selection from its first 30 ids. With 32
# teams the list is 64 ids long, its first 32 are the NHL teams in selection order, and the selection takes 32.
HOOKS += [
    {
        "name": "GMC-TEAMSELECT",
        "marker": "[NHL-GMC32]",
        "func": "void func_00E8E1F0(ppu_context* ctx) {",
        "before_func": 'extern "C" int nhl_t32_on; extern "C" void nhl_gmc_team_order(uint32_t list);   /* [NHL-GMC32] */',
        "edits": [
            ("{ int64_t a = (int32_t)ctx->gpr[3]; int64_t b = (int64_t)0x3B; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 28)) | (cr_val << 28); }",
             "        if (nhl_t32_on) { int64_t a = (int32_t)ctx->gpr[3]; int64_t b = (int64_t)0x3F; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 28)) | (cr_val << 28); }   /* [NHL-GMC32] hand-added: farm ids up to 63 */"),
            ("{ uint64_t _a = ctx->gpr[1]; uint64_t _r = _a + (uint64_t)(int64_t)(0x94); ctx->gpr[30] = _r; }",
             "        nhl_gmc_team_order(vm_read32(ctx->gpr[1] + 0x84));   /* [NHL-GMC32] hand-added: the 32 NHL ids first, nhl_online.cpp */"),
            ("{ uint64_t _a = ctx->gpr[23]; uint64_t _r = _a + (uint64_t)(int64_t)(4); ctx->gpr[23] = _r; }",
             "        if (nhl_t32_on && (int32_t)ctx->gpr[27] < 0x20) goto loc_00E8E454;   /* [NHL-GMC32] hand-added: 32 teams in the selection */"),
        ],
    },
]

# Online league: player/<id>/update (func_00259970) serialises the whole player record into a request buffer of
# 0x1400 bytes (func_0172D454 -> func_0172CDF4 allocates "RequestBuffer" with that size). Records near or over
# 5 KiB (long careers, long names) are cut at 5119 bytes, the server gets broken JSON and the update is lost.
# This is the only request built with a fixed size this small; 16 KiB leaves room for any player record.
HOOKS += [
    {
        "name": "PLAYER-UPDATE-BUFFER",
        "marker": "[NHL-PLAYERBUF]",
        "func": "void func_00259970(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[10] = (int64_t)(int32_t)(0x1400);",
             "        ctx->gpr[10] = (int64_t)(int32_t)(0x4000);   /* [NHL-PLAYERBUF] hand-added: request buffer 0x1400 -> 0x4000, player records over 5119 bytes were cut */"),
        ],
    },
]

# Online league: player/update/skaters|goalies (func_00259C84) sizes its request buffer as 5120 bytes per player
# (0x00259E10-0x00259E34: the list's length / 0x22C, then * 1024 + * 4096). Goalie records with a few seasons of
# career data are over 5 KiB: an update of two goalies (a player changing teams) went out cut at 10239 bytes, and
# the end-of-advance update of every goalie was 153119 of its 153600 bytes (2017-18). 8 KiB per player.
HOOKS += [
    {
        "name": "PLAYERS-UPDATE-BUFFER",
        "marker": "[NHL-PLAYERSBUF]",
        "func": "void func_00259C84(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[28] = (int64_t)(int32_t)ctx->gpr[28];",
             "        ctx->gpr[28] = (int64_t)(int32_t)((int32_t)ctx->gpr[28] / 5120 * 8192);   /* [NHL-PLAYERSBUF] hand-added: request buffer 5120 -> 8192 bytes per player, goalie records over 5 KiB were cut */"),
        ],
    },
]

# Online league: rookies/list (func_00214184, sent by func_01723FD0, which allocates its "ResponseBuffer" with the
# size it is given) reads the reply into 0x32000 bytes (200 KiB, about 1200 rookies). The draft class of the game's
# own junior pool, as offline, is about 1390 rookies (230 KiB): the request failed on draft day and the client went
# offline ("This EA server is currently not available"). 0x80000 (512 KiB) holds about 3000.
HOOKS += [
    {
        "name": "ROOKIES-LIST-BUFFER",
        "marker": "[NHL-ROOKIEBUF]",
        "func": "void func_00214184(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[10] = ctx->gpr[10] | 0x2000;",
             "        ctx->gpr[10] = (int64_t)(int32_t)(0x80000);   /* [NHL-ROOKIEBUF] hand-added: reply buffer 0x32000 -> 0x80000, a draft class of the whole junior pool did not fit */"),
        ],
    },
]

# Online league: player/draftable/<year> (func_0024D4C4, sent by func_0172C794) reads the reply into 8000 bytes,
# about 1600 ids. The junior pool of a larger roster (1624 draftable players, 8107 bytes) did not fit: at the
# season change the client asked three times and then stopped without a message. 0x4000 holds the 2000 ids the
# parser's array (func_01732808) takes; the server sends no more than that.
HOOKS += [
    {
        "name": "DRAFTABLE-LIST-BUFFER",
        "marker": "[NHL-DRAFTBUF]",
        "func": "void func_0024D4C4(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[10] = (int64_t)(int32_t)(0x1F40);",
             "        ctx->gpr[10] = (int64_t)(int32_t)(0x4000);   /* [NHL-DRAFTBUF] hand-added: reply buffer 8000 -> 0x4000 bytes, 1624 draftable ids did not fit */"),
        ],
    },
]

# GM Connected, one player (GET player/<id>/info, func_0023BCC0): the reply buffer is 0x1400 = 5120 bytes and a
# larger reply is dropped whole ("This EA server is currently not available"). A player's record is 5.1 KB of JSON
# and grows with every two-digit value: a goalie drafted by team 30 in round 3 came to 5123 bytes and ended the
# period advance of the day after the first draft; every record up to 5116 bytes had been taken.
HOOKS += [
    {
        "name": "PLAYER-INFO-BUFFER",
        "marker": "[NHL-PLAYERBUF]",
        "func": "void func_0023BCC0(ppu_context* ctx) {",
        "before_func": "",
        "edits": [
            ("ctx->gpr[10] = (int64_t)(int32_t)(0x1400);",
             "        ctx->gpr[10] = (int64_t)(int32_t)(0x2000);   /* [NHL-PLAYERBUF] hand-added: reply buffer 5120 -> 8192 bytes, a player record of 5123 bytes did not fit */"),
        ],
    },
]

# League set-up trace (nhl_league_setup_trace.cpp, off unless NHL_LEAGUE_SETUP_TRACE=1): the state write, the two
# offline set-up functions, the online one and the date builder. Read only.
HOOKS += [
    {
        "name": "LEAGUETRACE-%d" % which,
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void %s(ppu_context* ctx) {" % func,
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("void %s(ppu_context* ctx) {" % func,
             "        nhl_league_setup_trace(ctx, %d);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */" % which),
        ],
    }
    for which, func in ((1, "func_0022BA9C"), (2, "func_0027C08C"), (3, "func_00288A18"),
                        (4, "func_002C6530"), (5, "func_007336E8"),
                        # standings: the group filter, its setter and the lookup in the team tree
                        (6, "func_0039AB2C"), (7, "func_003A43D8"), (8, "func_00124AC8"),
                        # standings: a team's points
                        (9, "func_001260B0"),
                        # season: the phase moves on
                        (10, "func_00276AE4"),
                        # a roster read from the offline league (all-star teams)
                        (11, "func_0021E468"),
                        # online arena cache: store, lookup, and the reply of arena/info?arenaId=N
                        (12, "func_003E49F4"), (13, "func_003E48D8"), (14, "func_0020E2D0"),
                        # a single game is set up: the game teams and each player added to them
                        (15, "func_0021B048"), (16, "func_002A1A70"))
]
# ... and one inside a function: the roster check before a game (func_00218774, after func_001BA864).
HOOKS += [
    {
        "name": "LEAGUETRACE-17",
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void func_00218774(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("ctx->lr = 0x00218864; func_001BA864(ctx); DRAIN_TRAMPOLINE(ctx);",
             "        nhl_league_setup_trace(ctx, 17);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */"),
        ],
    },
    # Online play: the roster check compares the server's OSDK_ROSTER "CRC" with the local
    # roster version (func_00F1C448, strings in r31/r29 after strcmp), the tuner check the
    # local tuner CRC with the server's VERSION_i (func_00F5D834, r3/r4 before strcmp).
    {
        "name": "LEAGUETRACE-18",
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void func_00F1C448(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("ctx->lr = 0x00F1C4CC; func_00BCA470(ctx); DRAIN_TRAMPOLINE(ctx);",
             "        nhl_league_setup_trace(ctx, 40);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */"),
        ],
    },
    {
        "name": "LEAGUETRACE-19",
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void func_00F5D834(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("{ uint64_t _a = ctx->gpr[3]; uint64_t _r = _a + (uint64_t)(int64_t)(8); ctx->gpr[3] = _r; }",
             "        nhl_league_setup_trace(ctx, 41);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */"),
        ],
    },
    {
        "name": "LEAGUETRACE-20",
        "marker": "[NHL-LEAGUETRACE]",
        "func": "void func_00F1C5E0(ppu_context* ctx) {",
        "before_func": 'extern "C" void nhl_league_setup_trace(ppu_context* ctx, int which);   /* [NHL-LEAGUETRACE] */',
        "edits": [
            ("vm_write64(ctx->gpr[1] + 0x80, ctx->gpr[0]);",
             "        nhl_league_setup_trace(ctx, 42);   /* [NHL-LEAGUETRACE] hand-added: diagnostics, off unless NHL_LEAGUE_SETUP_TRACE=1 */"),
        ],
    },
]


def find_file(func_line):
    # the 32-team copies (func_X_t32) live in nhl/port/nhl_t32_funcs.cpp
    for path in sorted(glob.glob(os.path.join(RECOMP, "ppu_recomp_*.cpp"))) + [os.path.join(RECOMP, "..", "nhl_t32_funcs.cpp")]:
        if not os.path.exists(path):
            continue
        with open(path, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
            text = f.read()
        if func_line in text:
            return path, text
    return None, None


def apply_hook(hook, check_only):
    path, text = find_file(hook["func"])
    if path is None:
        print(f"  {hook['name']}: FUNCTION NOT FOUND ({hook['func']})")
        return False
    name = os.path.basename(path)
    lines = text.split("\n")
    start = next(i for i, l in enumerate(lines) if l.startswith(hook["func"]))
    end = next((i for i in range(start + 1, len(lines)) if lines[i].rstrip("\r") == "}"), len(lines))
    if any(hook["marker"] in l for l in lines[max(0, start - 1):end]):
        print(f"  {hook['name']}: present in {name}")
        return True
    if check_only:
        print(f"  {hook['name']}: MISSING (would go in {name})")
        return False
    # Edits are applied bottom-up so earlier indices stay valid.
    targets = []
    for anchor, insert in hook["edits"]:
        idx = next((i for i in range(start, end) if lines[i].strip() == anchor.strip()), None)
        if idx is None:
            print(f"  {hook['name']}: anchor '{anchor}' not found in {name}; nothing changed")
            return False
        targets.append((idx, insert))
    eol = "\r" if lines[start].endswith("\r") else ""
    for idx, insert in sorted(targets, reverse=True):
        lines.insert(idx + 1, insert + eol)
    if hook["before_func"]:
        lines.insert(start, hook["before_func"] + eol)
    with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write("\n".join(lines))
    print(f"  {hook['name']}: applied to {name}")
    return True


# Edge Geometry job recon (nhl_edge.c, LOCAL_PATCHES #268). Stage numbers = ST_* there; the
# first line of a lifted SPU function holds its register cache, so hooks go after `_ls`.
EDGE_FILE = os.path.join(HERE, "..", "nhl", "port", "spu", "nhl_prog_01DBF980", "spu_recomp.c")
EDGE_FUNC = "void nhl_prog_01DBF980_spu_func_%08X(spu_context* ctx) {"
EDGE_MARKER = "/* [NHL-EDGE] */"
# NHL_EDGE_SKIP=1: skip the work and report "nothing visible", so 0x1D0 takes Edge's own
# empty-hole path at 0x8E8. Those draws vanish; measures what the job costs the sim.
EDGE_SKIP = " if (nhl_edge_skip()) SPU_RET(ctx);"
# NHL_EDGE_DUMP=<dir> (Edge GPU step 0): regs + LS snapshot at each stage entry while a segment is dumped
def _snap(st): return "nhl_edge_snap((const void*)ctx, ctx->ls, %d); " % st
# NHL_EDGE_NATIVE=1 (#292, nhl_edge_native.c): native decompress + skin + compress
def _native(st): return " if (nhl_edge_native((void*)ctx, ctx->ls, %d)) SPU_RET(ctx);" % st
EDGE_HOOKS = {0x968: "nhl_edge_mark(1);", 0x22F0: _snap(2) + "nhl_edge_mark(2);",
              0xA048: _snap(3) + "nhl_edge_mark(3);" + EDGE_SKIP + _native(3),
              0xA0F8: _snap(4) + "nhl_edge_mark(4);" + EDGE_SKIP + _native(4), 0x7010: _snap(5) + "nhl_edge_mark(5);" + EDGE_SKIP,
              0x5C08: _snap(6) + "nhl_edge_mark(6); if (nhl_edge_skip()) { ctx->gpr[3]._u32[0] = 0; SPU_RET(ctx); }" + _native(6),
              0x2DB0: _snap(7) + "nhl_edge_mark(7);", 0x2A00: _snap(8) + "nhl_edge_mark(8);",
              0x4C70: _snap(9) + "nhl_edge_mark(9);" + _native(9), 0x2BC0: _snap(10) + "nhl_edge_mark(10);",
              0x30B0: _snap(11) + "nhl_edge_mark(11);", 0x3398: _snap(12) + "nhl_edge_mark(12);",
              0x1D0: "nhl_edge_seg(ctx->ls, ctx->gpr[3]._u32[0]); " + _snap(0),
              0xB0F8: "nhl_edge_put(ctx->ls, ctx->gpr[3]._u32[0], ctx->gpr[4]._u32[1], ctx->gpr[5]._u32[0], ctx->gpr[0]._u32[0]);"}
EDGE_DECLS = ("void nhl_edge_mark(unsigned stage); void nhl_edge_seg(const uint8_t* ls, uint32_t lsa); "
              "void nhl_edge_put(const uint8_t* ls, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t lr); "
              "void nhl_edge_snap(const void* regs, const uint8_t* ls, unsigned stage); "
              "int nhl_edge_native(void* c, uint8_t* ls, unsigned stage); "
              "int nhl_edge_skip(void);   " + EDGE_MARKER)


# The same Edge stages in SPU program 01EA4600 (code 0xEA0 higher, other job main): native path only.
EDGE2_FILE = os.path.join(HERE, "..", "nhl", "port", "spu", "nhl_prog_01EA4600", "spu_recomp.c")
EDGE2_FUNC = "void nhl_prog_01EA4600_spu_func_%08X(spu_context* ctx) {"
EDGE2_MARKER = "/* [NHL-EDGE2] */"
def _native2(st): return "if (nhl_edge_native((void*)ctx, ctx->ls, 0x100 | %d)) SPU_RET(ctx);" % st
EDGE2_HOOKS = {0xAEE8: _native2(3), 0xAF98: _native2(4), 0x6AA8: _native2(6), 0x5B10: _native2(9)}
EDGE2_DECLS = "int nhl_edge_native(void* c, uint8_t* ls, unsigned stage);   " + EDGE2_MARKER


def apply_edge_hooks(check_only):
    with open(EDGE_FILE, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
        lines = f.read().split("\n")
    if EDGE_DECLS in lines and all(any(c in l for l in lines) for c in EDGE_HOOKS.values()):
        print("  EDGE: present")
        return True
    if check_only:
        print("  EDGE: MISSING")
        return False
    lines = [l for l in lines if EDGE_MARKER not in l]   # an older hook set
    index = {l.rstrip("\r"): i for i, l in enumerate(lines) if l.startswith("void nhl_prog_")}
    targets = []
    for addr, call in EDGE_HOOKS.items():
        start = index.get(EDGE_FUNC % addr)
        if start is None:
            print("  EDGE: function %X not found; nothing changed" % addr)
            return False
        ls_line = next(i for i in range(start, start + 4) if "_ls = ctx->ls" in lines[i])
        targets.append((ls_line, "        " + call + "   " + EDGE_MARKER))
    for i, text in sorted(targets, reverse=True):
        lines.insert(i + 1, text)
    first = next(i for i, l in enumerate(lines) if l.startswith("void nhl_prog_"))
    lines.insert(first, EDGE_DECLS)
    with open(EDGE_FILE, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write("\n".join(lines))
    print("  EDGE: applied")
    return True


# EALayer3 decoder job recon / corpus capture (nhl_eal3.c; NEXT_STEPS "DE-EMULATION"). Stage
# numbers = ES_* there. The job is relocatable, so its functions carry `_cb` (load base).
EAL3_FILE = os.path.join(HERE, "..", "nhl", "port", "spu", "nhl_job_01DE9800", "spu_recomp.c")
EAL3_FUNC = "void nhl_job_01DE9800_spu_func_%08X(spu_context* ctx) {"
EAL3_MARKER = "/* [NHL-EAL3] */"
def _eal3(st): return "nhl_eal3_stage((const void*)ctx, ctx->ls, _cb, %d);" % st
# NHL_EAL3_NATIVE=1 (#305, nhl_eal3_native.c): native IMDCT + synthesis on the same LS buffers
def _eal3n(st): return " if (nhl_eal3_native((const void*)ctx, ctx->ls, _cb, %d)) SPU_RET(ctx);" % st
EAL3_HOOKS = {0x9E18: _eal3(1), 0x8C40: _eal3(2), 0x9FA0: _eal3(3), 0x90A8: _eal3(4) + _eal3n(4), 0xA110: _eal3(5),
              0xA998: _eal3(6) + _eal3n(6), 0xA168: _eal3(7), 0xA1AC: _eal3(8), 0xA3A8: _eal3(9)}
EAL3_DECLS = ("void nhl_eal3_stage(const void* regs, const uint8_t* ls, uint32_t code_base, unsigned stage); "
              "int nhl_eal3_native(const void* regs, uint8_t* ls, uint32_t code_base, unsigned stage);   " + EAL3_MARKER)


def apply_spu_hooks(tag, path, func_fmt, marker, hooks, decls, check_only):
    with open(path, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
        lines = f.read().split("\n")
    if decls in lines and all(any(c.replace("<pre>", "") in l for l in lines) for c in hooks.values()):
        if not tag.startswith("DMALOOP"): print("  %s: present" % tag)
        return True
    if check_only:
        print("  %s: MISSING" % tag)
        return False
    lines = [l for l in lines if marker not in l]   # an older hook set
    prefix = func_fmt.split("%")[0]
    index = {l.rstrip("\r"): i for i, l in enumerate(lines) if l.startswith(prefix)}
    targets = []
    for addr, call in hooks.items():
        start = index.get(func_fmt % addr)
        if start is None:
            print("  %s: function %X not found; nothing changed" % (tag, addr))
            return False
        if call.startswith("<pre>"):   # before the register cache is loaded (the hook edits ctx->gpr)
            targets.append((start, "        " + call[5:] + "   " + marker))
            continue
        ls_line = next(i for i in range(start, start + 4) if "_ls = ctx->ls" in lines[i])
        targets.append((ls_line, "        " + call + "   " + marker))
    for i, text in sorted(targets, reverse=True):
        lines.insert(i + 1, text)
    first = next(i for i, l in enumerate(lines) if l.startswith(prefix))
    lines.insert(first, decls)
    with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write("\n".join(lines))
    print("  %s: applied" % tag)
    return True


# Native Huffman pair loop of the EALayer3 decoder (#314, nhl/port/nhl_eal3_huff.inc): the include
# carries the code (built with the job's own helpers), the hook sits at the loop head.
EAL3H_MARKER = "/* [NHL-EAL3H] */"
EAL3H_DECLS = '#include "../../nhl_eal3_huff.inc"   ' + EAL3H_MARKER
EAL3H_HOOKS = {0x4E3C: "<pre>{ const int _hm = nhl_eal3_huff_mode(); if (_hm == 1) nhl_eal3_pairs(ctx); "
                       "else if (_hm >= 2) nhl_eal3_huff_check(ctx, ctx->gpr, ctx->ls, nhl_eal3_pair_dry); }"}


# Native table scan in eacgfx_base_command_dispatch_job (nhl_cmdscan.c, #307). Lifted names = LS address.
CMDSCAN_FILE = os.path.join(HERE, "..", "nhl", "port", "spu", "nhl_prog_01DB3300", "spu_recomp.c")
CMDSCAN_FUNC = "void nhl_prog_01DB3300_spu_func_%08X(spu_context* ctx) {"
CMDSCAN_MARKER = "/* [NHL-CMDSCAN] */"
CMDSCAN_HOOKS = {0xB36C: "<pre>nhl_cmdscan((void*)ctx, ctx->ls, 0);", 0xB348: "nhl_cmdscan((void*)ctx, ctx->ls, 1);"}
CMDSCAN_DECLS = "void nhl_cmdscan(void* regs, const uint8_t* ls, unsigned site);   " + CMDSCAN_MARKER


# Native loop for EA's chunked DMA transfer helper (#309, nhl_cmdscan.c). The same helper sits in
# 68 lifted images; DMALOOP_STEP is its lifted code, chunk for chunk, on a register file in place.
DMALOOP_MARKER = "/* [NHL-DMALOOP] */"
DMALOOP_STEP = (
    "int nhl_dma_mode(void); void nhl_dma_check(void* ctx, void* g, int (*step)(void*, void*, int)); "
    "static int nhl_dma_step(void* cv, void* gv, int live) { spu_context* ctx = (spu_context*)cv; u128* g = (u128*)gv; "
    "g[3] = spu_ori(g[9], 0); g[10] = spu_shlqbyi(g[8], 4); g[4] = spu_clgti(g[5], 3); g[6] = spu_clgti(g[5], 1); "
    "if (g[5]._u32[0] == 0) return 0; "
    "g[30] = spu_il(1); g[31] = spu_il(2); g[27] = spu_ceqi(g[4], 0); if (live) spu_wrch(ctx, MFC_LSA, g[3]); "
    "g[26] = spu_selb(g[30], g[31], g[6]); g[15] = spu_shlqbyi(g[8], 0); g[29] = spu_clgti(g[5], 7); g[28] = spu_il(4); "
    "g[25] = spu_clgti(g[5], 15); g[23] = spu_ceqi(g[29], 0); g[22] = spu_selb(g[28], g[26], g[27]); "
    "if (live) spu_wrch(ctx, MFC_EAH, g[15]); g[24] = spu_il(8); if (live) spu_wrch(ctx, MFC_EAL, g[10]); "
    "g[21] = spu_clgt(g[5], g[14]); g[18] = spu_andi(g[5], -16); g[19] = spu_ceqi(g[25], 0); "
    "g[20] = spu_selb(g[24], g[22], g[23]); g[6] = spu_ceqi(g[21], 0); g[17] = spu_selb(g[18], g[20], g[19]); "
    "g[16] = spu_il(16384); g[7] = spu_selb(g[16], g[17], g[6]); g[5] = spu_sf(g[7], g[5]); "
    "g[4] = spu_rotqmbyi(g[7], -4); g[9] = spu_a(g[9], g[7]); "
    "if (live) { spu_wrch(ctx, MFC_Size, g[7]); spu_wrch(ctx, MFC_TagID, g[12]); spu_wrch(ctx, MFC_Cmd, g[11]); } "
    "g[3] = spu_cg(g[8], g[4]); g[2] = spu_shufb(g[3], g[3], g[13]); g[2] = spu_addx(g[8], g[4], g[2]); "
    "g[8] = spu_ori(g[2], 0); return 1; }   " + DMALOOP_MARKER)
DMALOOP_CALL = ("<pre>{ const int _dm = nhl_dma_mode(); if (_dm == 1) { while (nhl_dma_step(ctx, ctx->gpr, 1)) { } SPU_RET(ctx); } "
                "if (_dm >= 2) nhl_dma_check(ctx, ctx->gpr, nhl_dma_step); }")


def apply_dmaloop_hooks(check_only):
    sys.path.insert(0, os.path.join(HERE, "..", "x360"))
    saved = sys.argv
    sys.argv = ["dmahelper_scan.py", os.path.join(HERE, "..", "bin", "EBOOT_v101.elf"), os.path.join(HERE, "..", "nhl", "port", "spu")]
    try:
        import dmahelper_scan
    finally:
        sys.argv = saved
    ok = True; done = 0
    for kind, ea, cond in dmahelper_scan.hits:
        name = "nhl_%s_%08X" % (kind, ea)
        path = os.path.join(HERE, "..", "nhl", "port", "spu", name, "spu_recomp.c")
        fmt = "void " + name + "_spu_func_%08X(spu_context* ctx) {"
        if apply_spu_hooks("DMALOOP " + name, path, fmt, DMALOOP_MARKER, {cond: DMALOOP_CALL}, DMALOOP_STEP, check_only): done += 1
        else: ok = False
    print("  DMALOOP: %d of %d images" % (done, len(dmahelper_scan.hits)))
    return ok


# League / team hooks (#332-#335), as data (nhl_hooks_data.py; see nhl_hooks_gen.py).
PORT = os.path.join(RECOMP, "..")
TID_SRC = os.path.join(PORT, "handwritten", "nhl_tid.h")
LG_HEAD = re.compile(r"^void (func_[0-9A-F]{8})(_t32)?\(ppu_context\* ctx\) \{(\s+/\*.*\*/)?$")
# [#338] An entry with 'wrap': the lifted function is renamed static func_X_game and the hand-written
# func_X (the wrapper, which calls it) goes before it, after a forward declaration.
LG_GAME = re.compile(r"^static void (func_[0-9A-F]{8})_game\(ppu_context\* ctx\) \{$")


def _md5(lines):
    return hashlib.md5("\n".join(lines).encode("latin-1")).hexdigest()


def _league_file(path, entries, check_only):
    """Applies the entries whose functions are in one file. Returns (present, applied, errors)."""
    with open(path, "r", encoding="latin-1", newline="") as f:
        text = f.read()
    eol = "\r\n" if "\r\n" in text else "\n"
    lines = text.split(eol)
    starts, games = {}, set()
    for i, l in enumerate(lines):
        g = LG_GAME.match(l)
        if g and g.group(1) in entries and "wrap" in entries[g.group(1)] and not entries[g.group(1)]["t32"]:
            starts[g.group(1)] = i   # already wrapped: the lifted body is func_X_game
            games.add(g.group(1))
            continue
        m = LG_HEAD.match(l)
        if m and m.group(1) in entries and m.group(1) not in games and bool(m.group(2)) == entries[m.group(1)]["t32"]:
            starts[m.group(1)] = i
    present = applied = errors = 0
    done = set()
    for name in sorted(starts, key=lambda k: -starts[k]):   # bottom-up: earlier indices stay valid
        e, s = entries[name], starts[name]
        end = next(i for i in range(s + 1, len(lines)) if lines[i] == "}")
        fn = lines[s:end + 1]
        wrapped = name in games
        if wrapped:
            fn[0] = f"void {name}(ppu_context* ctx) {{"
        h = _md5(fn)
        if h == e["md5"] and (wrapped or "wrap" not in e):
            done.add(name)
            continue
        tag = f"{name}{'_t32' if e['t32'] else ''}"
        if check_only:
            print(f"  LEAGUES {tag}: MISSING (would go in {os.path.basename(path)})")
            errors += 1
            continue
        if h != e["base_md5"] and h != e["md5"]:
            print(f"  LEAGUES {tag}: the lifted text is not the expected one "
                  f"(another lifter / EBOOT, or nhl_t32_extract.py not run); nothing changed in it")
            errors += 1
            continue
        if h != e["md5"]:
            for i, old, new in sorted(e["ops"], key=lambda o: -o[0]):
                assert fn[i:i + len(old)] == old, name
                fn[i:i + len(old)] = new
        assert _md5(fn) == e["md5"], name
        if "wrap" in e:
            fn[0] = f"static void {name}_game(ppu_context* ctx) {{"
            if not wrapped:
                fn = [f"static void {name}_game(ppu_context* ctx);"] + list(e["wrap"]) + fn
        lines[s:end + 1] = fn
        done.add(name)
        applied += 1
    # Declarations: each one above the FIRST hooked function of this file that needs it (a wrapped
    # function: above its forward declaration).
    starts = {}
    for i, l in enumerate(lines):
        m = LG_HEAD.match(l)
        if m and m.group(1) in done and bool(m.group(2)) == entries[m.group(1)]["t32"]:
            starts.setdefault(m.group(1), i)
    for name in done:
        if "wrap" in entries[name]:
            fwd = f"static void {name}_game(ppu_context* ctx);"
            if fwd in lines:
                starts[name] = lines.index(fwd)
    first = {}
    for name, s in starts.items():
        for d in entries[name]["decls"]:
            first[d] = min(first.get(d, s), s)
    missing = [(s, d) for d, s in first.items() if d not in lines[:s]]
    if missing and check_only:
        for s, d in missing:
            print(f"  LEAGUES {os.path.basename(path)}: declaration MISSING before line {s + 1}: {d[:70]}")
        errors += len(missing)
    elif missing:
        for s, d in sorted(missing, key=lambda x: -x[0]):   # bottom-up; same-line ones keep their order
            lines.insert(s, d)
    present = len(done) - applied
    if applied or (missing and not check_only):
        with open(path, "w", encoding="latin-1", newline="") as f:
            f.write(eol.join(lines))
    return present, applied, errors, set(starts) | done


def apply_league_hooks(check_only):
    sys.path.insert(0, HERE)
    import nhl_hooks_data
    ok = True
    tid = os.path.join(RECOMP, "nhl_tid.h")
    same = os.path.exists(tid) and open(tid, "rb").read() == open(TID_SRC, "rb").read()
    if not same:
        if check_only:
            print("  LEAGUES: recompiled/nhl_tid.h MISSING")
            ok = False
        else:
            shutil.copyfile(TID_SRC, tid)
    stock = {e["func"]: e for e in nhl_hooks_data.HOOKS if not e["t32"]}
    t32 = {e["func"]: e for e in nhl_hooks_data.HOOKS if e["t32"]}
    tot = [0, 0, 0]
    found = set()
    for path in sorted(glob.glob(os.path.join(RECOMP, "ppu_recomp_[0-9]*.cpp"))):
        with open(path, "r", encoding="latin-1", newline="") as f:
            text = f.read()
        if not any(("void %s(ppu_context* ctx) {" % k) in text for k in stock):
            continue
        p, a, er, names = _league_file(path, stock, check_only)
        tot[0] += p; tot[1] += a; tot[2] += er; found |= names
    t32_file = os.path.join(PORT, "nhl_t32_funcs.cpp")
    if t32:
        if not os.path.exists(t32_file):
            print("  LEAGUES: nhl/port/nhl_t32_funcs.cpp not found (run nhl_t32_extract.py first)")
            return False
        p, a, er, names = _league_file(t32_file, t32, check_only)
        tot[0] += p; tot[1] += a; tot[2] += er
        found |= {"t32:" + n for n in names}
    lost = [k for k in stock if k not in found] + [k + "_t32" for k in t32 if "t32:" + k not in found]
    for k in lost:
        print(f"  LEAGUES {k}: FUNCTION NOT FOUND")
    print(f"  LEAGUES: {tot[0]} present, {tot[1]} applied, {tot[2] + len(lost)} failed (of {len(nhl_hooks_data.HOOKS)})")
    return ok and tot[2] == 0 and not lost


def main():
    check_only = "--check" in sys.argv
    ok = all([apply_hook(h, check_only) for h in HOOKS]) and apply_edge_hooks(check_only)
    ok = apply_spu_hooks("EDGE2", EDGE2_FILE, EDGE2_FUNC, EDGE2_MARKER, EDGE2_HOOKS, EDGE2_DECLS, check_only) and ok
    ok = apply_league_hooks(check_only) and ok
    ok = apply_spu_hooks("EAL3", EAL3_FILE, EAL3_FUNC, EAL3_MARKER, EAL3_HOOKS, EAL3_DECLS, check_only) and ok
    ok = apply_spu_hooks("EAL3H", EAL3_FILE, EAL3_FUNC, EAL3H_MARKER, EAL3H_HOOKS, EAL3H_DECLS, check_only) and ok
    ok = apply_spu_hooks("CMDSCAN", CMDSCAN_FILE, CMDSCAN_FUNC, CMDSCAN_MARKER, CMDSCAN_HOOKS, CMDSCAN_DECLS, check_only) and ok
    ok = apply_dmaloop_hooks(check_only) and ok
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
