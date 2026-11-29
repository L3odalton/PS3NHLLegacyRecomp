/* [NHL-335] Team groups for pack leagues (Season mode). Shared by nhl_roster.cpp (the packs:
 * which teams, conferences and divisions a league has; their group ids 49..63) and
 * nhl_groups.cpp (the relocated group table and the Season group-tree builder). */
#pragma once
#include <stdint.h>

#define NHL_GROUP_STOCK 49        /* the game's table 0x21BABE8 has groups 0..48 */
#define NHL_GROUP_MAX   64        /* team group fields are 6 bits */

/* One pack league as Season sees it: teams in league-local order (index = local id, the same
 * order the pack schedule uses), and the group ids of the league, its conferences and divisions. */
struct NhlPackTree {
    int n;                 /* teams */
    int slot[60];          /* roster slot of local team i */
    int team_conf[60];     /* conference index of team i (-1: none) */
    int team_div[60];      /* division index of team i (-1: none) */
    int lg;                /* league group id */
    int nconf, conf_id[8];
    int ndiv, div_id[16], div_conf[16];
};

#ifdef __cplusplus
extern "C" {
#endif
/* 1 = league 22..31 is a pack league with a season (>= 2 teams); fills *out */
int nhl_pack_tree_info(int league, struct NhlPackTree* out);
/* the pack groups (ids 49..): returns the count; ids / names / leagues filled up to max */
int nhl_pack_group_list(int* ids, const char** names, int* leagues, int max);
#ifdef __cplusplus
}
#endif
