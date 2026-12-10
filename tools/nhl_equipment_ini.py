"""Write the jersey names (#338) and glove / helmet colours (#337) of every NHL team as an editable ini.

The port reads blocks like this from any USRDIR/teampacks/*.ini (see docs/TEAMPACKS.md):

    [BOS Home Reebok Helmet]      ; abbr, setup (Universal, a jersey name or "Variant N"), era, item
    main  = 27, 27, 27            ; R, G, B (0-255), or hex RRGGBB
    strap = 27, 27, 27
    logo  = 255, 255, 255

This tool reads the roster the game loaded last (the port writes it unpacked to
%TEMP%\\NHLLegacy_t32\\roster_loaded.db every time a roster loads: start the game once first) and writes
one block per setup each team has, with that roster's colours, so you only edit values. Running it
again over an existing file keeps every colour you changed and every block you added.

    python nhl_equipment_ini.py <out.ini> [--all]               (--all: every team, not only the NHL)
    python nhl_equipment_ini.py <roster or nhlng.db> <out.ini> [--all]
"""
import os
import re
import struct
import sys

LOC = ["Home", "Away", "Alt", "2006-07 Home", "2006-07 Away", "2006-07 2nd Home", "Vintage"]
ERA = {0: "Reebok", 1: "90s"}
HELMET = ["main", "strap", "logo"]
GLOVES = ["main", "middle", "middle piping", "thumb piping", "lower cuff", "wrist main", "wrist logo", "thumb", "extra piping"]
ZONE_FIELDS = [("VOaV", "GCnQ", "hyBI"), ("gssT", "bgZO", "QIHG"), ("nSCS", "wSLP", "biZH"), ("GgVP", "VowS", "CQuK"),
               ("JCjO", "GyeT", "lmIL"), ("wEBQ", "nkQV", "AUON"), ("bCLR", "gSCU", "zSgM"), ("CNbW", "hNmL", "GdYD"),
               ("lntX", "WzYK", "JDiC")]


class Db:
    """The game's database (DB v8): tables of MSB-first bit-packed rows."""

    def __init__(self, path):
        self.d = open(path, "rb").read()
        if self.d[:2] != b"DB":
            sys.exit(f"{path}: not a game database")
        be32 = lambda o: struct.unpack(">I", self.d[o:o + 4])[0]
        be16 = lambda o: struct.unpack(">H", self.d[o:o + 2])[0]
        n = be32(0x10)
        base = 0x18 + n * 8
        self.tabs = {}
        for t in range(n):
            name = self.d[0x18 + t * 8:0x18 + t * 8 + 4].decode("latin-1")
            h = base + be32(0x18 + t * 8 + 4)
            recb, cnt, nf = be32(h + 8), be16(h + 0x16), self.d[h + 0x1C]
            fields = {}
            for j in range(nf):
                f = h + 0x28 + j * 16
                fields[self.d[f + 8:f + 12].decode("latin-1")] = (be32(f + 4), be32(f + 12))
            self.tabs[name] = (recb, cnt, fields, h + 0x28 + nf * 16)

    def rows(self, tab):
        recb, cnt, fields, r0 = self.tabs[tab]
        for r in range(cnt):
            yield Row(self.d[r0 + r * recb:r0 + (r + 1) * recb], fields)


class Row:
    def __init__(self, raw, fields):
        self.raw, self.fields = raw, fields

    def __getitem__(self, f):
        off, bits = self.fields[f]
        v = 0
        for i in range(off, off + bits):
            v = v << 1 | (self.raw[i >> 3] >> (7 - (i & 7))) & 1
        return v

    def text(self, f):
        off, bits = self.fields[f]
        return self.raw[off // 8:off // 8 + bits // 8].split(b"\0")[0].decode("utf-8", "replace").replace("\u00ae", "").strip()


def colours(row, nz):
    return ["%d, %d, %d" % (row[r], row[g], row[b]) for r, g, b in ZONE_FIELDS[:nz]]


def read_ini(path):
    """header (lower case) -> (header as written, [(key, value)]) in file order"""
    blocks, cur = {}, None
    if not os.path.exists(path):
        return blocks
    for line in open(path, encoding="utf-8", errors="replace"):
        s = re.split(r"[;#]", line, 1)[0].strip()
        if s.startswith("["):
            head = s[1:s.find("]")].strip()
            cur = blocks.setdefault(" ".join(head.lower().split()), (head, []))
        elif cur is not None and "=" in s:
            k, v = s.split("=", 1)
            cur[1].append((" ".join(k.strip().lower().split()), v.strip()))
    return blocks


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) == 1:
        args.insert(0, os.path.join(os.environ.get("TEMP", "."), "NHLLegacy_t32", "roster_loaded.db"))
        if not os.path.exists(args[0]):
            sys.exit(f"{args[0]} not found: start the game once (it writes the loaded roster there), then run this again")
    if len(args) != 2:
        sys.exit(__doc__)
    db, out = Db(args[0]), args[1]
    everyone = "--all" in sys.argv

    teams = {}
    for r in db.rows("ttOk"):
        if everyone or r["jjMx"] == 0:                       # league 0 = NHL
            teams[r["qEfv"]] = (r.text("RPbr"), r.text("JkmY"))
    jerseys = {}                                           # team -> [(era, variant, loc)]
    for r in db.rows("wgjx"):
        if r["gXCm"] in teams:
            jerseys.setdefault(r["gXCm"], []).append((0 if r["RLVc"] == 1 else 1, r["TccF"], r["gZuU"], f'{r["RLVc"]}_{r["LQDG"]}_{r["TccF"]}'))
    equip = {}                                             # (team, item, era, variant) -> brand-0 row (else any)
    for r in db.rows("vbHh"):
        t = r["BSXd"] - 1
        if t in teams and r["MpJj"] in (5, 8):
            k = (t, r["MpJj"], r["RbhV"], r["TccF"])
            if k not in equip or r["LWKT"] == 0:
                equip[k] = r

    old = read_ini(out)
    used = set()
    seen = {}                                              # jersey id -> the name the game showed (the port notes them)
    sp = os.path.join(os.environ.get("TEMP", "."), "NHLLegacy_t32", "jersey_names_seen.txt")
    if os.path.exists(sp):
        for line in open(sp, encoding="utf-8", errors="replace"):
            if " = " in line:
                k, v = line.split(" = ", 1)
                seen[k.strip()] = v.strip()
    o = ["; NHL uniforms: jersey names and helmet / glove colours (written by tools/nhl_equipment_ini.py).",
         ";",
         "; Each jersey has an id like 1_12_2, the same numbers as its texture (fe/ion/artassets/jerseys/jersey_1_12_2.big):",
         ";   1    era: 1 = Reebok (modern), 0 = 90s (CCM / retro)",
         ";   12   the team's art number",
         ";   2    which of the team's jerseys",
         "; The comment after each block says whose jersey it is.",
         ";",
         ";   [1_12_2 Jersey]   name = the name on the jersey select screen (empty = the game's own)",
         ";   [1_12_2 Helmet]   the helmet worn with that jersey",
         ";   [1_12_2 Gloves]   the gloves worn with that jersey (every glove brand)",
         ";   [FLA Universal Reebok Helmet] / Gloves: worn by every jersey that has no helmet / gloves of its own",
         ";",
         "; Colours: R, G, B (each 0-255) or hex RRGGBB. Delete a line to keep the game's colour; blocks you",
         "; leave as they are change nothing. No ; or # in names. Full guide: docs/TEAMPACKS.md.",
         ""]
    for t in sorted(teams, key=lambda t: teams[t][0]):
        abbr, name = teams[t]
        o += ["", f"; ===== {abbr}  {name} ====="]
        # equipment variant 0 = universal (worn by every jersey without its own row);
        # jersey variant N wears equipment variant N + 1
        setups = []                                        # (era, equipment variant, label, comment)
        eras = sorted({0, 1} | {e for (tt, _, e, _) in equip if tt == t})
        for era in eras:
            mine = sorted((v, l, jid) for e, v, l, jid in jerseys.get(t, []) if e == era)
            setups.append((era, 0, "Universal", None, False, None, None))
            for v, l, jid in mine:
                ln = LOC[l] if l < len(LOC) else f"Loc {l}"
                unique = sum(1 for _, l2, _ in mine if l2 == l) == 1 and l < len(LOC)
                same = sorted(v2 for v2, l2, _ in mine if l2 == l)
                which = "" if len(same) == 1 else f" ({same.index(v) + 1} of {len(same)})"
                setups.append((era, v + 1, ln if unique else f"Variant {v}", f"{ln}, jersey {jid}", True, jid,
                               f"{abbr} {ln} jersey{which}, {ERA.get(era, f'era {era}')} era"))
            for (tt, item, e, ev) in sorted(equip):
                if tt == t and e == era and ev > 0 and not any(s[0] == era and s[1] == ev for s in setups):
                    setups.append((era, ev, f"Variant {ev - 1}", f"variant {ev - 1}: no jersey of this era uses it", False, None, None))

        def kept(*heads):                                  # the user's block under the new or the old (long) header
            for h in heads:
                k = " ".join(h.lower().split())
                if k in old:
                    used.add(k)
                    return old[k][1]
            return None

        for era, ev, label, note, is_jersey, jid, who in setups:
            long_base = f"{abbr} {label} {ERA.get(era, f'Era {era}')}"
            if is_jersey:                                  # [NHL-338] the jersey's name on the select screen
                head = f"{jid} Jersey"                     # [NHL-374] by the jersey's id
                tag = f"{who}; the game calls it: {seen[jid]}" if jid in seen else f"{who}; empty name = the game's own"
                o.append(f"[{head}]".ljust(22) + f"; {tag}")
                vals = {"name": ""}
                mine_old = kept(head, f"{long_base} Jersey")
                if mine_old is not None:
                    vals.update({k: v2 for k, v2 in mine_old})
                o += [f"{k} = {v2}".rstrip() for k, v2 in vals.items()]
                o.append("")
            for item, zones in ((8, HELMET), (5, GLOVES)):
                iname = "Helmet" if item == 8 else "Gloves"
                long_head = f"{long_base} {iname}"
                head = f"{jid} {iname}" if is_jersey else long_head   # [NHL-374] a jersey's own by its id
                row = equip.get((t, item, era, ev))
                if ev == 0:
                    users = [s[5] for s in setups if s[0] == era and s[1] > 0 and s[4]
                             and (t, item, era, s[1]) not in equip]
                    tag = (f"{abbr} {ERA.get(era, f'era {era}')} era: worn by every jersey without its own"
                           + (f" ({', '.join(users)})" if users else " (all have one)"))
                else:
                    tag = f"{iname.lower()} worn with the {who}" if is_jersey else f"{abbr} {note}"
                    if row is None:
                        if not is_jersey:
                            continue
                        row = equip.get((t, item, era, 0))
                        tag += " - wears Universal until you change a colour here"
                if row is None:
                    continue
                o.append(f"[{head}]".ljust(22 if is_jersey else 42) + f"; {tag}")
                vals = dict(zip(zones, colours(row, len(zones))))
                mine_old = kept(head, long_head)
                if mine_old is not None:                   # keep the user's values
                    vals = {z: c for z, c in vals.items() if any(k == z for k, _ in mine_old)}
                    vals.update({k: v2 for k, v2 in mine_old})
                w = max(len(z) for z in zones)
                o += [f"{z.ljust(w)} = {vals[z]}" for z in zones if z in vals]
                o += [f"{k.ljust(w)} = {v2}" for k, v2 in vals.items() if k not in zones]
                o.append("")
    extra = [k for k in old if k not in used]
    if extra:
        o += ["", "; ===== your own blocks ====="]
        for k in extra:
            o.append(f"[{old[k][0]}]")
            o += [f"{z} = {v}" for z, v in old[k][1]]
            o.append("")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    open(out, "w", encoding="utf-8", newline="\r\n").write("\n".join(o) + "\n")
    print(f"{out}: {len(teams)} teams, {sum(1 for l in o if l.startswith('['))} blocks"
          f"{f', {len(used)} kept from the old file' if used else ''}")


if __name__ == "__main__":
    main()
