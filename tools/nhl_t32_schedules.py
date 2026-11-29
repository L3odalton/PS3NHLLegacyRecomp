"""[NHL local patch #330] The real NHL regular-season schedules for the season switch.

    python -I tools/nhl_t32_schedules.py [first season] [last season]     (default 2021 2026)

Fetches every club's season schedule from NHL's public API (api-web.nhle.com, no key, nothing
sent but the request), keeps the regular-season games (gameType 2) once each, and writes
nhl/t32/schedules.json: {"2022": [[date "YYYY-MM-DD", away, home], ...], ...} keyed by the
autumn year, sorted by date and game id. The dates are the local game dates NHL lists.
Run once; the result is built into the exe (nhl_t32_seasons.inc, tools/nhl_t32_seasons_inc.py).
"""
import json
import os
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..', 'nhl', 't32', 'schedules.json'))
CLUBS = ['ANA', 'BOS', 'BUF', 'CGY', 'CAR', 'CHI', 'COL', 'CBJ', 'DAL', 'DET', 'EDM', 'FLA', 'LAK', 'MIN', 'MTL',
         'NSH', 'NJD', 'NYI', 'NYR', 'OTT', 'PHI', 'PIT', 'SJS', 'SEA', 'STL', 'TBL', 'TOR', 'VAN', 'VGK', 'WSH', 'WPG']


def clubs(year):
    return CLUBS + (['ARI'] if year < 2024 else ['UTA'])


def fetch(club, year):
    url = f'https://api-web.nhle.com/v1/club-schedule-season/{club}/{year}{year + 1}'
    req = urllib.request.Request(url, headers={'User-Agent': 'schedule-fetch/1.0'})
    for attempt in range(4):
        try:
            return json.load(urllib.request.urlopen(req, timeout=30))['games']
        except Exception as e:   # noqa: BLE001 -- retry, then give up loudly
            if attempt == 3:
                raise SystemExit(f'{url}: {e}')
            time.sleep(2 + attempt * 3)


def main():
    first = int(sys.argv[1]) if len(sys.argv) > 1 else 2021
    last = int(sys.argv[2]) if len(sys.argv) > 2 else 2026
    out = json.load(open(OUT)) if os.path.exists(OUT) else {}
    for year in range(first, last + 1):
        games = {}
        for club in clubs(year):
            for g in fetch(club, year):
                if g.get('gameType') == 2:
                    games[g['id']] = (g['gameDate'], g['awayTeam']['abbrev'], g['homeTeam']['abbrev'])
            time.sleep(0.2)
        rows = [list(games[k]) for k in sorted(games, key=lambda k: (games[k][0], k))]
        per = {}
        for _d, a, h in rows:
            per[a] = per.get(a, 0) + 1
            per[h] = per.get(h, 0) + 1
        print(f'{year}-{(year + 1) % 100:02d}: {len(rows)} games, {len(per)} teams, '
              f'{min(per.values())}-{max(per.values())} each, {rows[0][0]} .. {rows[-1][0]}', flush=True)
        out[str(year)] = rows
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    json.dump(out, open(OUT, 'w'), separators=(',', ':'))
    print('wrote', OUT)


if __name__ == '__main__':
    main()
