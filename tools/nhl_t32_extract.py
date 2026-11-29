"""[NHL local patch #329] Puck Peak's 32-team patch as a switchable copy of the functions it changes.

    python -I tools/nhl_t32_extract.py [--check]

Inputs: nhl/t32/baseline/recompiled and nhl/t32/patched/recompiled (tools/nhl_t32_lift.py, both
already through nhl_ppu_flags.py). Every function whose text differs between them is one the
patch changes. Writes:
  nhl/port/nhl_t32_funcs.cpp   those functions from the patched lift, renamed func_X_t32
  nhl/port/recompiled/*.cpp    a first line in each stock func_X (marked [NHL-T32]):
                               if (nhl_t32_on) { func_X_t32(ctx); return; }
A changed function whose stock text in nhl/port/recompiled is not the baseline's (a hand hook,
a probe) stops the script: its 32-team copy would lose that hook. Run it again after a relift
(it removes its old lines first). --check: report only.
"""
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.normpath(os.path.join(HERE, '..'))
T32 = os.path.join(WORK, 'nhl', 't32')
PORT = os.path.join(WORK, 'nhl', 'port')
RECOMP = os.path.join(PORT, 'recompiled')
HEAD = re.compile(r'^void (func_[0-9A-F]{8})\(ppu_context\* ctx\) \{$')
MARK = '[NHL-T32]'


def functions(path):
    """{name: [lines]} of the lifted functions in one file, and the file's lines before the first one."""
    lines = open(path, encoding='latin-1').read().split('\n')
    out, pre, cur = {}, [], None
    for ln in lines:
        m = HEAD.match(ln)
        if m:
            cur = m.group(1)
            out[cur] = [ln]
            continue
        if cur is None:
            pre.append(ln)
            continue
        out[cur].append(ln)
        if ln == '}':
            cur = None
    return out, pre


def tree(folder):
    funcs, where, pre = {}, {}, None
    for p in sorted(glob.glob(os.path.join(folder, 'ppu_recomp_[0-9]*.cpp'))):
        f, p0 = functions(p)
        if pre is None:
            pre = p0
        for k, v in f.items():
            funcs[k] = v
            where[k] = p
    return funcs, where, pre


# [#330] The year: Puck Peak's patch shows the game's 2015 as 2026 (11 later) in these lifted lines. Each
# reads nhl_t32_k instead (the chosen season's autumn year - 2015, nhl_t32.cpp). Every old text must be in
# its function exactly once. The date converter (0x733704 cave) moves the game's years 2010 .. 2015+k-1,
# Puck Peak's window 2010-2025 for k = 11.
YEAR_REWRITES = {
    'func_0040E388': [('ctx->gpr[6] = ctx->gpr[3] + (int64_t)(0xB);',          # GetCurrentSeasonYearRangeForLeague
                       'ctx->gpr[6] = ctx->gpr[3] + (int64_t)(nhl_t32_k);')],
    'func_002E3FD0': [('_r = _a + (uint64_t)(int64_t)(0x7EA);',                 # GetSeasonYear: 2015 + k
                       '_r = _a + (uint64_t)(int64_t)(2015 + nhl_t32_k);')],
    'func_00163294': [('ctx->gpr[25] = ctx->gpr[3] + (int64_t)(0xB);',         # age of a birth year at a date
                       'ctx->gpr[25] = ctx->gpr[3] + (int64_t)(nhl_t32_k);')],
    'func_00373478': [('ctx->gpr[3] = ctx->gpr[3] + (int64_t)(-11);',          # age as a fraction
                       'ctx->gpr[3] = ctx->gpr[3] + (int64_t)(-nhl_t32_k);')],
    'func_004044A0': [('ctx->gpr[23] = ctx->gpr[3] + (int64_t)(0xB);',         # GetSalaryCapYearStrings
                       'ctx->gpr[23] = ctx->gpr[3] + (int64_t)(nhl_t32_k);')],
    'func_00409100': [('_r = _a + (uint64_t)(int64_t)(0xC);',                   # GetTeamMatchIDByDate: league year + k + 1
                       '_r = _a + (uint64_t)(int64_t)(nhl_t32_k + 1);')],
    'func_007336E8': [('uint64_t b = (uint64_t)0x10;',                          # date converter: years 2010 .. 2015+k-1
                       'uint64_t b = (uint64_t)(5 + nhl_t32_k);'),
                      ('ctx->gpr[29] = ctx->gpr[4] + (int64_t)(0xB);',          # ... move k later
                       'ctx->gpr[29] = ctx->gpr[4] + (int64_t)(nhl_t32_k);')],
    # [#330] The two AHL clubs past slot 61 (Puck Peak: Coachella Valley 234, Henderson 235) are the roster's own
    # slots (nhl_t32_farm, set by the season converter): the farm list (keys 62 / 63), the Pacific's fill, and
    # slot -> farm key.
    'func_00230AF4': [('ctx->gpr[4] = ctx->gpr[27] + (int64_t)(0xAC);',
                       'ctx->gpr[4] = (uint64_t)(int64_t)nhl_t32_farm[ctx->gpr[27] & 1];'),
                      ('ctx->gpr[4] = ctx->gpr[28] + (int64_t)(0xAC);',
                       'ctx->gpr[4] = (uint64_t)(int64_t)nhl_t32_farm[ctx->gpr[28] & 1];'),
                      ('ctx->gpr[3] = (int64_t)(int32_t)(0xEA);', 'ctx->gpr[3] = (int64_t)nhl_t32_farm[0];'),
                      ('ctx->gpr[3] = (int64_t)(int32_t)(0xEB);', 'ctx->gpr[3] = (int64_t)nhl_t32_farm[1];')],
    'func_0027D5C4': [('ctx->gpr[6] = ctx->gpr[6] + (int64_t)(-172);',
                       'ctx->gpr[6] = (int32_t)ctx->gpr[6] == nhl_t32_farm[1] ? 63 : 62;')],
    # [#330] The salary cap by season (Puck Peak stage X: 2026-27 on): the chosen season's real numbers.
    'func_004A8C00': [('/* [NHL-T32] Puck Peak 32-team code in place of 0xF821FF61 at 0x004A8C00 */',
                       '/* [NHL-T32] Puck Peak 32-team code in place of 0xF821FF61 at 0x004A8C00 */ '
                       'ctx->gpr[3] = (uint64_t)nhl_t32_cap((int32_t)ctx->gpr[4], (int32_t)ctx->gpr[5]); return;')],
}


def year_rewrite(name, lines):
    out = list(lines)
    for old, new in YEAR_REWRITES.get(name, ()):
        hits = [i for i, ln in enumerate(out) if old in ln]
        if len(hits) != 1:
            sys.exit(f'{name}: "{old}" found {len(hits)} times (relift changed the text?)')
        out[hits[0]] = out[hits[0]].replace(old, new)
    return out


def strip_marks(lines):
    return [ln for ln in lines if MARK not in ln]


def main():
    check = '--check' in sys.argv
    base, _, _ = tree(os.path.join(T32, 'baseline', 'recompiled'))
    pat, _, pre = tree(os.path.join(T32, 'patched', 'recompiled'))
    cur, where, _ = tree(RECOMP)
    changed = sorted(k for k in pat if base.get(k) != pat[k])
    new = [k for k in changed if k not in base]
    print(f'{len(base)} baseline functions, {len(pat)} patched, {len(changed)} changed ({len(new)} new)')
    if new:
        sys.exit('functions only in the patched lift: ' + ', '.join(new[:10]))
    hooked = [k for k in changed if strip_marks(cur.get(k, [])) != base[k]]
    for k in hooked:
        print(f'  {k}: the port tree differs from the baseline lift (hook/probe?) in {os.path.basename(where.get(k, "?"))}')
    if hooked:
        sys.exit('stopped: put those hooks into the 32-team copies by hand first')
    if check:
        return
    # the copies
    body = ['/* [NHL local patch #329] Generated by tools/nhl_t32_extract.py -- do not edit by hand.',
            ' * The functions Puck Peak\'s 32-team patch changes (github.com/MatusRiedl/nhl-legacy-pc-online-blueline,',
            ' * MIT; nhl/t32/puckpeak_101_patch.yml), lifted from the patched 1.01 EBOOT. The stock',
            ' * func_X runs func_X_t32 instead while nhl_t32_on is set (nhl_t32.cpp). */']
    body += pre[1:] if pre and pre[0].startswith('/*') else pre
    missing = [k for k in YEAR_REWRITES if k not in changed]
    if missing:
        sys.exit('year sites not among the changed functions: ' + ', '.join(missing))
    body += ['', 'extern "C" int nhl_t32_on;', 'extern "C" int nhl_t32_k;   /* the season: autumn year - 2015 (#330) */',
             'extern "C" int nhl_t32_farm[2];   /* the roster\'s Coachella Valley / Henderson slots (#330) */',
             'extern "C" unsigned nhl_t32_cap(int row, int season);   /* floor / cap / salaries by season (#330) */', '']
    for k in changed:
        fn = year_rewrite(k, pat[k])
        fn[0] = fn[0].replace(f'void {k}(', f'void {k}_t32(')
        body += fn + ['']
    open(os.path.join(PORT, 'nhl_t32_funcs.cpp'), 'w', encoding='latin-1', newline='\r\n').write('\n'.join(body))
    # the switch in each stock function
    files = {}
    for k in changed:
        files.setdefault(where[k], []).append(k)
    for p in sorted(glob.glob(os.path.join(RECOMP, 'ppu_recomp_[0-9]*.cpp'))):
        text = open(p, encoding='latin-1', newline='').read()
        eol = '\r\n' if '\r\n' in text else '\n'
        lines = [ln for ln in text.split(eol) if MARK not in ln]
        names = set(files.get(p, ()))
        if not names and len(lines) == len(text.split(eol)):
            continue
        out = []
        for ln in lines:
            m = HEAD.match(ln)
            if m and m.group(1) in names:
                k = m.group(1)
                out += [f'extern "C" int nhl_t32_on; void {k}_t32(ppu_context* ctx);   /* {MARK} */', ln,
                        f'    if (nhl_t32_on) {{ {k}_t32(ctx); return; }}   /* {MARK} 32 teams (Puck Peak) */']
            else:
                out.append(ln)
        open(p, 'w', encoding='latin-1', newline='').write(eol.join(out))
    print(f'wrote nhl_t32_funcs.cpp ({len(changed)} functions), switches in {len(files)} files')


if __name__ == '__main__':
    main()
