"""[NHL-T32 bagm] Be a GM with 32 teams: a hand edit to the generated nhl/port/nhl_t32_funcs.cpp.
Run after tools/nhl_t32_extract.py (idempotent, latin-1 safe):
  python -I tools/nhl_t32_bagm.py
func_003C5FC4_t32: the draft's playoff round comes from the team manager (*0x0220805C) when the
standings query reads 0 (otherwise picks 17-32 are garbage and the draft crashes). Legacy's AHL
has four divisions natively, so it needs no AHL change (NHL 14 / NHL 15 do).
"""
import os
p = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'nhl', 'port', 'nhl_t32_funcs.cpp')
t = open(p, 'rb').read().decode('latin-1')
nl = '\r\n' if '\r\n' in t[:5000] else '\n'
HELPER = '''/* [NHL-T32 bagm] The draft order (func_003C5FC4_t32) splits the teams by their standings query's column 137, the
 * playoff round reached (team record +0xC4). In NHL 14 (same code) the query's team records always read 0 there
 * in Be a GM: every team counted as a non-playoff team, picks 17-32 were stack garbage (the same player drafted
 * again, then a crash). The playoffs write the round into the team manager's records (func_003E6184 called at
 * 0x0012D8E4, the manager at *0x0220805C: +0x18 records of 200 bytes, team id at +8, round at +0xC4, +0x1C
 * count), so a 0 from the query is replaced by the manager's value for that row's team (no change when the
 * query has it). */
static void t32_draft_playoff_round(ppu_context* ctx, uint32_t query)
{
    const uint32_t at = (uint32_t)ctx->gpr[1] + 0x284;   /* func_003A19A8's result word */
    if (vm_read32(at) != 0) return;
    const int row = (int)ctx->gpr[30];
    const uint32_t map = vm_read32(query + 0x5C), rows = vm_read32(query + 0x24);
    if (!map || !rows) return;
    const uint32_t rec = vm_read32(rows + 24 * vm_read32(map + 4 * row) + 0x10);
    const uint32_t mgr = vm_read32(0x0220805C);
    if (!rec || !mgr) return;
    const uint32_t team = vm_read8(rec + 8), n = vm_read32(mgr + 0x1C), arr = vm_read32(mgr + 0x18);
    for (uint32_t i = 0; i < n && i < 1024; i++)
        if (vm_read8(arr + 200 * i + 8) == team) { vm_write32(at, vm_read8(arr + 200 * i + 0xC4)); return; }
}

'''
CALL = '        t32_draft_playoff_round(ctx, (uint32_t)ctx->gpr[%d]);   /* [NHL-T32 bagm] */'
if 'static void t32_draft_playoff_round' not in t:
    sig = 'void func_003C5FC4_t32(ppu_context* ctx) {'
    assert t.count(sig) == 1
    t = t.replace(sig, HELPER.replace('\n', nl) + sig, 1)
for lr, reg in (('0x003C635C', 25), ('0x003C6694', 27)):
    a = '        ctx->lr = %s; func_003A19A8(ctx); DRAIN_TRAMPOLINE(ctx);' % lr
    assert t.count(a) == 1, lr
    if (a + nl + CALL % reg) not in t:
        t = t.replace(a, a + nl + CALL % reg)
open(p, 'wb').write(t.encode('latin-1'))
print('nhl_t32_funcs.cpp: Be a GM 32-team edit in place')
