"""Edit an extended roster DB in NHLView NG, which crashes on leagues it doesn't know (22 and up).

NHLView NG has a fixed list of 16 league names (0-15). A raw roster DB whose teams use league 22+
(the #332 "more leagues" range) makes it crash on open with "Access violation ... Read of address 00000010".

  python -I tdb_league_swap.py out  <roster.db> <for_nhlview.db>            teams in league 22+ -> league 13 (Custom)
  python -I tdb_league_swap.py back <edited.db> <result.db> --from <roster.db>
        every team that was in league 22+ in <roster.db> gets that league back (matched by team id),
        the rest of the edited file stays as NHLView saved it
  python -I tdb_league_swap.py check <db>                                   structure + checksum check
  python -I tdb_league_swap.py nhlview-ini <db>       prints [league N] sections for nhlview_leagues.ini
        (the nhlview_leagues version.dll): every conference / division id the teams of leagues 16+ use

Raw DB v8 only (not the PS3 save container). Never writes over its input.
"""
import os
import struct
import sys

PARK = 13  # Custom


def crc_msb(data):
    c = 0xFFFFFFFF
    for b in data:
        c ^= b << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if c & 0x80000000 else (c << 1) & 0xFFFFFFFF
    return c


class Db:
    def __init__(self, path):
        self.path = path
        self.d = bytearray(open(path, "rb").read())
        d = self.d
        if d[:2] != b"DB":
            sys.exit(f"{path}: not a raw roster database (DB v8)")
        n = struct.unpack_from(">I", d, 0x10)[0]
        base = 0x18 + n * 8
        self.tabs = {}
        for t in range(n):
            name = d[0x18 + t * 8:0x1C + t * 8].decode("latin-1")
            h = base + struct.unpack_from(">I", d, 0x1C + t * 8)[0]
            recb = struct.unpack_from(">I", d, h + 8)[0]
            cap, cnt = struct.unpack_from(">HH", d, h + 0x14)
            nf = d[h + 0x1C]
            fields = {}
            for j in range(nf):
                f = h + 0x28 + j * 16
                fields[d[f + 8:f + 12].decode("latin-1")] = struct.unpack_from(">I", d, f + 4)[0], struct.unpack_from(">I", d, f + 12)[0]
            self.tabs[name] = dict(h=h, recb=recb, cap=cap, cnt=cnt, fields=fields, r0=h + 0x28 + nf * 16)

    def problems(self):
        d, out = self.d, []
        if struct.unpack_from(">I", d, 8)[0] != len(d):
            out.append("header size != file length")
        if crc_msb(d[:0x14]) != struct.unpack_from(">I", d, 0x14)[0]:
            out.append("header checksum wrong")
        for name, t in self.tabs.items():
            if crc_msb(d[t["h"] + 4:t["h"] + 0x24]) != struct.unpack_from(">I", d, t["h"] + 0x24)[0]:
                out.append(f"{name}: table checksum wrong")
            if t["cnt"] > t["cap"]:
                out.append(f"{name}: count {t['cnt']} > capacity {t['cap']}")
            if t["r0"] + t["cap"] * t["recb"] > len(d):
                out.append(f"{name}: runs past end of file")
        return out

    def get(self, tab, row, field):
        t = self.tabs[tab]
        bo, nb = t["fields"][field]
        base = t["r0"] + row * t["recb"]
        v = 0
        for i in range(bo, bo + nb):
            v = v << 1 | (self.d[base + (i >> 3)] >> (7 - (i & 7))) & 1
        return v

    def set(self, tab, row, field, value):
        t = self.tabs[tab]
        bo, nb = t["fields"][field]
        if value >> nb:
            sys.exit(f"{tab}.{field} is {nb} bits: {value} does not fit")
        base = t["r0"] + row * t["recb"]
        for k, i in enumerate(range(bo, bo + nb)):
            m = 1 << (7 - (i & 7))
            if (value >> (nb - 1 - k)) & 1:
                self.d[base + (i >> 3)] |= m
            else:
                self.d[base + (i >> 3)] &= ~m & 0xFF

    def teams(self):
        """team id -> (row, league)"""
        return {self.get("ttOk", r, "qEfv"): (r, self.get("ttOk", r, "jjMx")) for r in range(self.tabs["ttOk"]["cnt"])}

    def summary(self):
        t = self.tabs["ttOk"]
        return f"{t['cnt']} teams, team id {t['fields']['qEfv'][1]} bits, league {t['fields']['jjMx'][1]} bits"


def write(db, out):
    if os.path.abspath(out) == os.path.abspath(db.path) or os.path.exists(out):
        sys.exit(f"{out} exists (or is the input): pick a new name")
    open(out, "wb").write(db.d)
    bad = Db(out).problems()
    print(f"wrote {out}: {Db(out).summary()}; check: {'OK' if not bad else bad}")


def main():
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "check":
        db = Db(a[1])
        print(f"{a[1]}: {db.summary()}; check: {db.problems() or 'OK'}")
        hi = sorted(tid for tid, (_, lg) in db.teams().items() if lg > 15)
        print(f"teams in leagues NHLView can't show (16+): {len(hi)}")
    elif len(a) == 2 and a[0] == "nhlview-ini":
        db = Db(a[1])
        t = db.tabs["ttOk"]
        for f in ("uTwO", "KMGC"):
            if f not in t["fields"]:
                sys.exit(f"ttOk.{f} (conference / division) not in this roster")
        leagues = {}
        for r in range(t["cnt"]):
            lg = db.get("ttOk", r, "jjMx")
            if lg > 15:
                conf, div = db.get("ttOk", r, "uTwO"), db.get("ttOk", r, "KMGC")
                leagues.setdefault(lg, {}).setdefault(conf, {}).setdefault(div, 0)
                leagues[lg][conf][div] += 1
        if not leagues:
            print("; no teams in leagues 16-31")
        for lg in sorted(leagues):
            print(f"[league {lg}]")
            for conf in sorted(leagues[lg]):
                print(f"conference {conf} = Conference {conf}")
                for div, n in sorted(leagues[lg][conf].items()):
                    print(f"division {div} = Division {div}".ljust(32) + f"; {n} team{'s' if n != 1 else ''}")
            print()
    elif len(a) == 3 and a[0] == "out":
        db = Db(a[1])
        moved = 0
        for tid, (row, lg) in db.teams().items():
            if lg > 15:
                db.set("ttOk", row, "jjMx", PARK)
                moved += 1
        print(f"{moved} teams moved to league {PARK} for NHLView")
        write(db, a[2])
    elif len(a) == 5 and a[0] == "back" and a[3] == "--from":
        ed, orig = Db(a[1]), Db(a[4])
        if ed.summary() != orig.summary():
            print(f"WARNING: layout changed in the editor: {orig.summary()} -> {ed.summary()}")
        et = ed.teams()
        back = missing = 0
        for tid, (_, lg) in orig.teams().items():
            if lg > 15:
                if tid not in et:
                    missing += 1
                    continue
                row, now = et[tid]
                if now != lg:
                    ed.set("ttOk", row, "jjMx", lg)
                    back += 1
        print(f"{back} teams put back in their league{f'; {missing} of them no longer exist' if missing else ''}")
        write(ed, a[2])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
