/* [NHL-333] more teams: the runtime TeamInfo struct (func_001276A0) keeps the team id as a byte at +8
 * (copy at +0xA). With nhl_more_teams the high byte goes to the struct's padding byte +0xB and the
 * readers combine. One list-row struct (ppu_recomp_036) keeps it at +0 / +3 the same way.
 * [NHL-354] The high byte is TAGGED (0xA0 | bit 8, nhl_tid_hi). A struct the hooked writers never
 * touch carries whatever its padding held, which read as a team past 255 (suspected cause of the empty
 * Be a GM jersey select, player report 12-06: "undefined" for every team, only with packs on). An untagged byte
 * = high byte 0 (the stock team ids); nhl_tid_stray (nhl_roster.cpp) notes each address once. */
#pragma once
extern "C" int nhl_more_teams;
extern "C" void nhl_tid_stray(uint64_t at, uint32_t byte);
static inline uint8_t nhl_tid_hi(uint64_t id) { return (uint8_t)(0xA0u | ((uint32_t)(id >> 8) & 1u)); }
static inline uint32_t nhl_tid_join(uint32_t lo, uint64_t hi_at)
{
    if (!nhl_more_teams) return lo;
    const uint32_t h = vm_read8(hi_at);
    if ((h & 0xFEu) == 0xA0u) return lo | (h & 1u) << 8;
    if (h) nhl_tid_stray(hi_at, h);
    return lo;
}
static inline uint32_t nhl_tid_a(uint64_t a) { return nhl_tid_join(vm_read8(a), a + 1); }
static inline uint32_t nhl_tid_8(uint64_t a) { return nhl_tid_join(vm_read8(a), a + 3); }
