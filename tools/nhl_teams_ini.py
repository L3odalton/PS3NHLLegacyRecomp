"""Write every NHL team's identity as an editable team ini (#339).

The port reads blocks like this from any USRDIR/teampacks/*.ini (see docs/TEAMPACKS.md):

    [BOS Team]                    ; BOS = the team's key (its art abbreviation): never changes
    city       = Boston
    name       = Boston Bruins
    abbr       = BOS              ; the abbreviation the game shows
    line1      = BOSTON           ; menu lines (small / big)
    line2      = BRUINS
    conference = Eastern          ; Eastern / Western
    division   = Atlantic         ; Atlantic / Metropolitan / Central / Pacific
    color1     = 221, 155, 38     ; the team colours, R, G, B (0-255)
    color2     = 35, 31, 32

Text values come from what the game showed (the port notes them in %TEMP%\\NHLLegacy_t32\\team_text_seen.txt
as menus show them); a text the game has not shown yet stays empty (= the game's own), with the roster's
value in a comment. Conference, division and colours come from the roster the game loaded last
(%TEMP%\\NHLLegacy_t32\\roster_loaded.db). Running it again keeps every value you set and fills empty texts
the game has shown since.

    python nhl_teams_ini.py <out.ini> [--all]               (--all: every team, not only the NHL)
    python nhl_teams_ini.py <roster or nhlng.db> <out.ini> [--all]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nhl_equipment_ini import Db, read_ini  # noqa: E402

CONF = {1: "Western", 2: "Eastern"}
DIV = {3: "Pacific", 4: "Central", 5: "Atlantic", 6: "Metropolitan"}
TEXT = [("city", "NHLCityName_", "ITNQ"), ("name", "NHLTeamName_", "JkmY"), ("abbr", "NHLTeamName_Abbr3_", "nnsx"),
        ("line1", "TEAMLINE1_", None), ("line2", "TEAMLINE2_", None)]
KEYS = ["city", "name", "abbr", "line1", "line2", "conference", "division", "color1", "color2"]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    tmp = os.path.join(os.environ.get("TEMP", "."), "NHLLegacy_t32")
    if len(args) == 1:
        args.insert(0, os.path.join(tmp, "roster_loaded.db"))
        if not os.path.exists(args[0]):
            sys.exit(f"{args[0]} not found: start the game once (it writes the loaded roster there), then run this again")
    if len(args) != 2:
        sys.exit(__doc__)
    db, out = Db(args[0]), args[1]
    everyone = "--all" in sys.argv
    seen = {}
    sp = os.path.join(tmp, "team_text_seen.txt")
    if os.path.exists(sp):
        for line in open(sp, encoding="utf-8", errors="replace"):
            if " = " in line:
                k, v = line.split(" = ", 1)
                seen[k.strip()] = v.strip()

    old = read_ini(out)
    used, unseen = set(), 0
    o = ["; Team names, abbreviations, menu lines, conference, division and colours, one block per team",
         "; (written by tools/nhl_teams_ini.py). [BOS Team]: BOS is the team's key and never changes.",
         "; Text left empty = the game's own (the roster's value is in the comment). No ; or # in a text.",
         "; conference = Eastern / Western; division = Atlantic / Metropolitan / Central / Pacific.",
         "; color1 / color2 = the team colours, R, G, B (each 0-255). Full guide: docs/TEAMPACKS.md.",
         ""]
    rows = [r for r in db.rows("ttOk") if everyone or r["jjMx"] == 0]   # league 0 = NHL
    for r in sorted(rows, key=lambda r: r.text("RPbr")):
        key = r.text("RPbr")
        if not key:
            continue
        head = f"{key} Team"
        hk = " ".join(head.lower().split())
        vals, notes = {}, {}
        for k, prefix, field in TEXT:
            vals[k] = seen.get(prefix + key, "")
            if not vals[k]:
                unseen += 1
                if field:
                    notes[k] = f"roster: {r.text(field)}; empty = the game's own"
                else:
                    notes[k] = "empty = the game's own (not shown yet)"
        vals["conference"] = CONF.get(r["uTwO"], str(r["uTwO"]))
        vals["division"] = DIV.get(r["KMGC"], str(r["KMGC"]))
        vals["color1"] = "%d, %d, %d" % (r["AmXZ"], r["jeqM"], r["QWUE"])
        vals["color2"] = "%d, %d, %d" % (r["dfLX"], r["mHCi"], r["FvEq"])
        if hk in old:                                      # keep the user's values (an empty text takes the new one)
            used.add(hk)
            for k, v in old[hk][1]:
                if v or k not in vals:
                    vals[k] = v
                    notes.pop(k, None)
        o.append(f"[{head}]".ljust(42) + f"; {r.text('JkmY')}")
        for k in KEYS + [k for k in vals if k not in KEYS]:
            line = f"{k.ljust(10)} = {vals[k]}".rstrip()
            o.append(line.ljust(40) + f"; {notes[k]}" if k in notes else line)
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
    print(f"{out}: {len(rows)} teams{f', {len(used)} kept from the old file' if used else ''}"
          f"{f', {unseen} texts not shown by the game yet (left empty)' if unseen else ''}")


if __name__ == "__main__":
    main()
