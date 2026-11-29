/* [NHL-333] more teams: the runtime TeamInfo struct (func_001276A0) keeps the team id as a byte at +8
 * (copy at +0xA). With nhl_more_teams the high byte goes to the unused +0xB and the readers combine. */
#pragma once
extern "C" int nhl_more_teams;
static inline uint32_t nhl_tid_a(uint64_t a) { uint32_t v = vm_read8(a); if (nhl_more_teams) v |= (uint32_t)vm_read8(a + 1) << 8; return v; }
static inline uint32_t nhl_tid_8(uint64_t a) { uint32_t v = vm_read8(a); if (nhl_more_teams) v |= (uint32_t)vm_read8(a + 3) << 8; return v; }
