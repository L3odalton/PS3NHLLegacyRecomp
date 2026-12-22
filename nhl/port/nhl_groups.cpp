/* [NHL local patch #335] Season groups for pack leagues (KHL etc.).
 *
 * Season lists, schedules and ranks teams through a GROUP TREE per league: the settings object
 * (vtable 0x1CD79A0) holds one tree per league slot at +0x22F0 (0x1C each) and a team list at
 * +0x1798 (0x1E4 each: count, 60 u32 roster slots, 60 flags). func_002310F8(mode, league, ?, tree,
 * list) fills both with a hard-coded builder per league (0 NHL func_00230DF8 .. 11 WHL func_0022FE08);
 * any other league got none -> an empty Select Team list (tmplay58). Tree node (0x1C): +0 group id,
 * +4/+8 team count / u32 array, +0x10/+0x14 child count / child pointers, +0x18 DFS index
 * (func_00124C64). Builders: func_00123C40 ctor, func_00123D48 dtor, func_00124474(node, n, ids)
 * teams, func_00124534(node, n, nodes) children (deep copy), func_001243A8(root, global, local) id
 * remap; func_001309D0 / func_001309F0 team list clear / add.
 *
 * Group ids index the table 0x21BABE8 (49 x {name text key, league code}); its readers (name / code
 * lookups only) get a 64-entry copy here (nhl_group_tab) with the pack groups at 49..63. */
#include "ppu_recomp.h"
#include "nhl_groups.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <chrono>

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
#define DRAIN_TRAMPOLINE(ctx) do { \
    while (g_trampoline_fn) { \
        void(*_tf)(void*) = g_trampoline_fn; \
        g_trampoline_fn = 0; \
        _tf((void*)(ctx)); \
    } \
} while(0)

extern "C" uint8_t* vm_base;
extern "C" uint32_t ppu_hle_inject_base;
extern "C" uint32_t nhl_league_map_va;            /* #332 league -> code (32 entries) */
extern "C" uint32_t nhl_group_tab = 0;            /* the 64-entry copy (0 = stock table in use) */

static const uint32_t kGroupTab = 0x021BABE8u;

static uint32_t rd32(uint32_t a) { const uint8_t* p = vm_base + a; return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wr32(uint32_t a, uint32_t v) { uint8_t* p = vm_base + a; p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static bool str_is(uint32_t a, const char* s) { return a && strncmp((const char*)vm_base + a, s, strlen(s) + 1) == 0; }

/* Boot (after the #332 league tables): the copy at inject + 0x140600, names at + 0x140800 (32 bytes
 * each; nhl_loc_team_text answers them as their own text). */
extern "C" void nhl_groups_boot(void)
{
    if (!ppu_hle_inject_base || !nhl_league_map_va) return;
    if (!str_is(rd32(kGroupTab), "NHL") || !str_is(rd32(kGroupTab + 48 * 8), "CUSTOM_TEAMS") || rd32(kGroupTab + 48 * 8 + 4) != 5 ||
        rd32(kGroupTab + 49 * 8) != 0) {
        printf("[boot] groups: group table not the 1.01 game's -- left off\n");
        return;
    }
    int ids[NHL_GROUP_MAX]; const char* names[NHL_GROUP_MAX]; int leagues[NHL_GROUP_MAX];
    const int n = nhl_pack_group_list(ids, names, leagues, NHL_GROUP_MAX);
    if (n <= 0) return;
    const uint32_t tab = ppu_hle_inject_base + 0x00140600u, str = ppu_hle_inject_base + 0x00140800u;
    memcpy(vm_base + tab, vm_base + kGroupTab, NHL_GROUP_STOCK * 8);
    memset(vm_base + tab + NHL_GROUP_STOCK * 8, 0, (NHL_GROUP_MAX - NHL_GROUP_STOCK) * 8);
    memset(vm_base + str, 0, (NHL_GROUP_MAX - NHL_GROUP_STOCK) * 32);
    for (int i = 0; i < n && i < NHL_GROUP_MAX; i++) {
        const int id = ids[i];
        if (id < NHL_GROUP_STOCK || id >= NHL_GROUP_MAX) continue;
        const uint32_t s = str + (uint32_t)(id - NHL_GROUP_STOCK) * 32;
        strncpy((char*)vm_base + s, names[i], 31);
        wr32(tab + id * 8, s);
        wr32(tab + id * 8 + 4, rd32(nhl_league_map_va + (uint32_t)leagues[i] * 4));   /* the league's code (#332 map) */
        printf("[boot] groups: %d = %s (league %d)\n", id, names[i], leagues[i]);
    }
    nhl_group_tab = tab;
    printf("[boot] groups: table copied to 0x%08X, %d pack group(s)\n", tab, n);
    fflush(stdout);
}

/* [NHL-335] Season sim-pick guard. Sim hang seen once (tmplay73/74, not since): func_001528EC (ppu_recomp_013) picks, per side (r19 0/1),
 * a candidate at obj+0x4634+side*0x18 (count obj+0x467C+side*4) whose +0x10 equals r3 (0 when
 * obj+0x475C+side*4 < 5, else func_0032E21C's random) -- and loops forever when none can match.
 * After 200000 misses: dump both sides once, then take the first candidate's value (1 = go on). */
extern "C" int nhl_sim_pick_stuck(ppu_context* ctx)
{
    static int dumped = 0;
    const uint32_t o = (uint32_t)ctx->gpr[20], side = (uint32_t)ctx->gpr[19];
    if (dumped < 4) {
        dumped++;
        printf("[simpick] STUCK obj %08X side %u want r3=%d (r18 %d) flag46A0 %d state30 %d 474C %08X\n", o, side,
               (int)(int32_t)ctx->gpr[3], (int)(int32_t)ctx->gpr[18], vm_base[o + 0x46A0], (int)rd32(o + 0x30), rd32(o + 0x474C));
        for (uint32_t s = 0; s < 2; s++) {
            const int cnt = (int)rd32(o + 0x467C + s * 4);
            printf("[simpick]  side %u count %d sel475C %d chosen466C %08X 4684 %d\n", s, cnt, (int)rd32(o + 0x475C + s * 4),
                   rd32(o + 0x466C + s * 4), (int)rd32(o + 0x4684 + s * 4));
            for (int j = 0; j < 6; j++) {
                const uint32_t p = rd32(o + 0x4634 + s * 0x18 + j * 4);
                if (!p || p >= 0xF0000000u) { printf("[simpick]   [%d] %08X\n", j, p); continue; }
                printf("[simpick]   [%d] %08X: %08X %08X %08X %08X %08X %08X %08X %08X\n", j, p, rd32(p), rd32(p + 4), rd32(p + 8),
                       rd32(p + 0xC), rd32(p + 0x10), rd32(p + 0x14), rd32(p + 0x18), rd32(p + 0x1C));
            }
        }
        fflush(stdout);
    }
    const int cnt = (int)rd32(o + 0x467C + side * 4);
    if (cnt <= 0) return 0;
    const uint32_t p = rd32(o + 0x4634 + side * 0x18);
    if (!p || p >= 0xF0000000u) return 0;
    ctx->gpr[3] = (uint64_t)(int64_t)(int32_t)rd32(p + 0x10);
    return 1;
}

static void gcall(ppu_context* ctx, void (*f)(ppu_context*), uint64_t a3, uint64_t a4 = 0, uint64_t a5 = 0, uint64_t a6 = 0)
{
    ctx->gpr[3] = a3; ctx->gpr[4] = a4; ctx->gpr[5] = a5; ctx->gpr[6] = a6;
    ctx->lr = 0x00231328;   /* func_002310F8's join point (only a return address for the callee) */
    f(ctx); DRAIN_TRAMPOLINE(ctx);
}

/* [NHL-LC] The season of an online league. Its roster, dates, caps and schedule come from the server; only the
 * years the game shows and the ages it counts hang on nhl_t32_k, one number for the whole program. So that one
 * player can be in leagues of different seasons, the number is set when a league is loaded: online the server
 * names the league's first autumn year in a state of its own, 110 (the game's own end at 105); a server that
 * does not know it, and every offline league, gets the season of the player's mod or settings.
 * Hook: tools/nhl_hooks.py LEAGUE-SEASON in func_00272BD4, where r31 holds the states' manager and r30 the
 * competition (+4 its league, +8 its tier). func_0022BC08(manager, type, out, league, tier, 0) reads a state
 * and returns 1 when it is there. */
extern "C" int nhl_t32_on, nhl_t32_k, nhl_t32_own_k;
extern "C" void nhl_t32_league_season(ppu_context* ctx)
{
    static const uint32_t kStateSeason = 110;
    if (!nhl_t32_on) return;
    int k = nhl_t32_own_k;
    if (vm_base[0x0240BD24]) {
        const uint64_t manager = ctx->gpr[31], lr = ctx->lr;
        uint64_t regs[32];
        for (int i = 0; i < 32; i++) regs[i] = ctx->gpr[i];
        const uint32_t league = rd32((uint32_t)regs[30] + 4);
        ctx->gpr[1] -= 0x100;                      /* a frame of our own: back chain at +0, the value at +0x80 */
        const uint32_t sp = (uint32_t)ctx->gpr[1];
        wr32(sp, 0); wr32(sp + 4, (uint32_t)regs[1]);
        wr32(sp + 0x80, 0);
        ctx->gpr[7] = 0; ctx->gpr[8] = 0;          /* tier 0 */
        gcall(ctx, func_0022BC08, manager, kStateSeason, sp + 0x80, (uint64_t)(int64_t)(int32_t)league);
        const int year = (int)rd32(sp + 0x80);
        for (int i = 0; i < 32; i++) ctx->gpr[i] = regs[i];
        ctx->lr = lr;
        if (year > 2015 && year < 2100) k = year - 2015;
    }
    if (k != nhl_t32_k) printf("[season] league loaded: %d-%02d\n", 2015 + k, (2016 + k) % 100);
    nhl_t32_k = k;
}

/* [NHL-LC] The game counts its seasons from 2015 and the 32-team patch moves only some of the places that show
 * them. The stats table of a player and the lists of award winners print the year from the data, so the season
 * on screen read 2015/2016 there. Years from 2015 on are the league's own seasons and move with it; earlier
 * ones are real seasons from the game's data and stay. `r` holds the first year, r + 1 the second.
 * Hooks: tools/nhl_hooks_data.py, tag NHL-YEAR, in func_00370E84 (stats), func_002C2940 and func_002C2214. */
extern "C" void nhl_t32_show_years(ppu_context* ctx, int r)
{
    if (!nhl_t32_on || (int32_t)ctx->gpr[r] < 2015) return;
    ctx->gpr[r] += nhl_t32_k;
    ctx->gpr[r + 1] += nhl_t32_k;
}

/* [NHL-335] clinch letters for pack leagues. func_0037CFC4 (standings view: DB query at view+8, col 9 =
 * league-local team, col 0x88 = stored status 3 X / 4 Y / 5 Z, 0..2 none) hooked at its return. The
 * stored status is wrong for pack leagues (tmplay80/83: every East team X at GP 51), so it is
 * recomputed here from the same query: 0x8C GP, 0x8E W, 0x90 L, 0x92 OTL, 0x99 PTS (tmplay83 dump) and
 * the pack tree's conferences / divisions; NHL format (top 3 per division + 2 wildcards per conference,
 * the bracket tmplay77 showed). Mid-season only mathematically safe letters (ties count as a loss);
 * season over = the final order (PTS, W). r1 = func_0037CFC4's frame, sp+0x70 its out buffer (+0x100 = 2). */
static int g_tree_league = -1;   /* league of the last Season group-tree build (func_002310F8) */
extern "C" int nhl_pack_team_games(int league, int local);
extern "C" uint64_t nhl_clinch_status(ppu_context* ctx, uint32_t view, int team, uint64_t v)
{
    const int lg = g_tree_league;
    if (lg < 22 || lg > 31 || team < 0 || team >= 60) return v;
    const uint32_t q = rd32(view + 8);
    if (!q) return v;
    static NhlPackTree t;
    static int t_lg = -1;
    if (t_lg != lg) { if (!nhl_pack_tree_info(lg, &t)) return v; t_lg = lg; }

    static uint32_t c_q = 0;
    static int64_t c_ms = 0;
    static int c_stat[60];
    const int64_t now = (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (c_q != q || now - c_ms > 500) {
        const uint64_t r3s = ctx->gpr[3], r4s = ctx->gpr[4], r5s = ctx->gpr[5], r6s = ctx->gpr[6], lrs = ctx->lr;
        const uint32_t out = (uint32_t)ctx->gpr[1] + 0x70;
        wr32(out + 0x100, 2);
        gcall(ctx, func_003A5CE0, q);
        const int rows = (int)(int32_t)ctx->gpr[3];
        auto col = [&](int r, uint32_t c) { wr32(out, 0); gcall(ctx, func_003A19A8, q, (uint32_t)r, c, out); return (int)(int32_t)rd32(out); };
        int pts[60], w[60], maxp[60], have[60] = {};
        bool over = true;
        int nfound = 0;
        if (rows == t.n) {
            for (int r = 0; r < rows; r++) {
                const int id = col(r, 9);
                if (id < 0 || id >= t.n || have[id]) continue;
                have[id] = 1; nfound++;
                pts[id] = col(r, 0x99); w[id] = col(r, 0x8E);
                const int gp = col(r, 0x8C), g = nhl_pack_team_games(lg, id), rem = g > gp ? g - gp : 0;
                maxp[id] = pts[id] + 2 * rem;
                if (rem) over = false;
            }
        }
        ctx->gpr[3] = r3s; ctx->gpr[4] = r4s; ctx->gpr[5] = r5s; ctx->gpr[6] = r6s; ctx->lr = lrs;
        if (nfound != t.n) { c_q = 0; return v; }   /* not this league's standings */
        c_q = q; c_ms = now;
        const bool divs = t.ndiv > 0;
        auto same_conf = [&](int a, int b) { return t.nconf == 0 || t.team_conf[a] == t.team_conf[b]; };
        auto same_div = [&](int a, int b) { return divs && t.team_div[a] == t.team_div[b]; };
        auto ahead = [&](int a, int b) { return pts[a] != pts[b] ? pts[a] > pts[b] : w[a] != w[b] ? w[a] > w[b] : a < b; };
        for (int i = 0; i < t.n; i++) {
            int st = 2;
            if (over) {
                int conf_rank = 0, div_rank = 0;
                for (int j = 0; j < t.n; j++) if (j != i && ahead(j, i)) { if (same_conf(i, j)) conf_rank++; if (same_div(i, j)) div_rank++; }
                bool in = false;
                if (divs) {
                    if (div_rank < 3) in = true;
                    else {   /* wildcard: rank among the conference's non top-3 teams */
                        int wc = 0;
                        for (int j = 0; j < t.n; j++) {
                            if (j == i || !same_conf(i, j) || !ahead(j, i)) continue;
                            int dj = 0;
                            for (int k = 0; k < t.n; k++) if (k != j && same_div(j, k) && ahead(k, j)) dj++;
                            if (dj >= 3) wc++;
                        }
                        in = wc < 2;
                    }
                } else in = conf_rank < (t.nconf ? 8 : 16);
                st = conf_rank == 0 ? 5 : (divs && div_rank == 0) ? 4 : in ? 3 : 2;
            } else {
                int conf_pass = 0, div_pass = 0;
                for (int j = 0; j < t.n; j++) if (j != i && maxp[j] >= pts[i]) { if (same_conf(i, j)) conf_pass++; if (same_div(i, j)) div_pass++; }
                const bool in = divs ? (div_pass <= 2 || conf_pass <= 4) : conf_pass < (t.nconf ? 8 : 16);
                st = conf_pass == 0 ? 5 : (divs && div_pass == 0) ? 4 : in ? 3 : 2;
            }
            c_stat[i] = st;
        }
    }
    return team < t.n ? (uint64_t)(int64_t)c_stat[team] : v;
}

/* [NHL-335] func_002310F8 hook (ppu_recomp_020, modes 0/1/4/5): a pack league's tree + team list.
 * Like the game's WHL builder: divisions under conferences under the league, team ids global (roster
 * slots) while building, then remapped to league-local (list index); no conferences = one group like
 * the Swiss builder. 1 = built (the caller goes on to the DFS numbering). */
extern "C" int nhl_pack_tree(ppu_context* ctx, int league, uint32_t tree, uint32_t list)
{
    static NhlPackTree t;   /* Season builds on one thread; keep it off the host stack */
    g_tree_league = league;   /* the clinch hook's "pack league season active" signal */
    if (league < 22 || league > 31 || !nhl_pack_tree_info(league, &t)) return 0;
    const uint64_t sp0 = ctx->gpr[1];
    const uint32_t fr = (uint32_t)sp0 - 0x500;
    vm_write64(fr, sp0);   /* back chain */
    ctx->gpr[1] = fr;
    const uint32_t arr = fr + 0x80, cn = fr + 0x180, dn = fr + 0x260;   /* 60 ids | 8 conference nodes | 16 division nodes */
    if (list) {
        gcall(ctx, func_001309D0, list);
        for (int i = 0; i < t.n; i++) gcall(ctx, func_001309F0, list, (uint32_t)t.slot[i]);
    }
    if (tree) {
        if (t.nconf == 0) {
            for (int i = 0; i < t.n; i++) wr32(arr + i * 4, (uint32_t)i);
            wr32(tree, (uint32_t)t.lg);
            gcall(ctx, func_00124474, tree, (uint32_t)t.n, arr);
        } else {
            for (int c = 0; c < t.nconf; c++) {
                const uint32_t node = cn + c * 0x1C;
                gcall(ctx, func_00123C40, node);
                int nd = 0;
                for (int d = 0; d < t.ndiv; d++) {
                    if (t.div_conf[d] != c) continue;
                    const uint32_t dnode = dn + nd * 0x1C;
                    gcall(ctx, func_00123C40, dnode);
                    wr32(dnode, (uint32_t)t.div_id[d]);
                    int k = 0;
                    for (int i = 0; i < t.n; i++) if (t.team_div[i] == d) wr32(arr + 4 * k++, (uint32_t)t.slot[i]);
                    gcall(ctx, func_00124474, dnode, (uint32_t)k, arr);
                    nd++;
                }
                wr32(node, (uint32_t)t.conf_id[c]);
                if (nd) {
                    gcall(ctx, func_00124534, node, (uint32_t)nd, dn);
                    for (int d = 0; d < nd; d++) gcall(ctx, func_00123D48, dn + d * 0x1C);
                } else {
                    int k = 0;
                    for (int i = 0; i < t.n; i++) if (t.team_conf[i] == c) wr32(arr + 4 * k++, (uint32_t)t.slot[i]);
                    gcall(ctx, func_00124474, node, (uint32_t)k, arr);
                }
            }
            wr32(tree, (uint32_t)t.lg);
            gcall(ctx, func_00124534, tree, (uint32_t)t.nconf, cn);
            for (int i = 0; i < t.n; i++) gcall(ctx, func_001243A8, tree, (uint32_t)t.slot[i], (uint32_t)i);
            for (int c = 0; c < t.nconf; c++) gcall(ctx, func_00123D48, cn + c * 0x1C);
        }
    }
    ctx->gpr[1] = sp0;
    static int logged[10];
    if (!logged[league - 22]++) {
        printf("[teams] season: league %d group tree built (%d teams, group %d, %d conference(s), %d division(s))\n", league, t.n, t.lg, t.nconf, t.ndiv);
        fflush(stdout);
    }
    return 1;
}
