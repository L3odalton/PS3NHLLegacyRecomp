"""[NHL local patch #330] The real AHL regular-season schedules for the season switch's farm calendar.

    python -I tools/nhl_t32_ahl_schedules.py [first season] [last season]     (default 2021 2026)

Reads the AHL's HockeyTech feed (lscluster.hockeytech.com, the public key theahl.com sends with every page,
as Puck Peak's tools/providers/hockeytech.py uses it; nothing sent but the request) and writes
nhl/t32/ahl_schedules.json: {"2022": {"games": [[date "YYYY-MM-DD", home id, away id], ...],
"teams": {id: name}}, ...} keyed by the autumn year, sorted by date and game id. Run once; the result is
built into the exe (nhl_t32_ahl.inc, tools/nhl_t32_sched_inc.py).
"""
import json
import os
import sys
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..', 'nhl', 't32', 'ahl_schedules.json'))
FEED = 'https://lscluster.hockeytech.com/feed/index.php'
KEY = '50c2cd9b5e18e390'


def call(view, **params):
    q = dict(feed='modulekit', view=view, key=KEY, client_code='ahl', fmt='json', lang='en', **params)
    req = urllib.request.Request(f'{FEED}?{urllib.parse.urlencode(q)}', headers={'User-Agent': 'schedule-fetch/1.0'})
    for attempt in range(4):
        try:
            return json.load(urllib.request.urlopen(req, timeout=60))['SiteKit']
        except Exception as e:   # noqa: BLE001 -- retry, then give up loudly
            if attempt == 3:
                raise SystemExit(f'{view} {params}: {e}')
            time.sleep(2 + attempt * 3)


def main():
    first = int(sys.argv[1]) if len(sys.argv) > 1 else 2021
    last = int(sys.argv[2]) if len(sys.argv) > 2 else 2026
    seasons = call('seasons')['Seasons']
    out = json.load(open(OUT)) if os.path.exists(OUT) else {}
    for year in range(first, last + 1):
        sid = next((s['season_id'] for s in seasons if s.get('playoff') == '0'
                    and 'regular' in (s.get('season_name') or '').lower()
                    and (s.get('start_date') or '')[:4] == str(year)), None)
        if sid is None:
            raise SystemExit(f'no AHL regular season starting in {year}')
        games = call('schedule', season_id=sid)['Schedule']
        games.sort(key=lambda g: (g['date_played'], int(g['game_id'])))
        teams = {}
        rows = []
        for g in games:
            teams[g['home_team']] = g['home_team_name']
            teams[g['visiting_team']] = g['visiting_team_name']
            rows.append([g['date_played'], g['home_team'], g['visiting_team']])
        per = {}
        for _d, h, a in rows:
            per[h] = per.get(h, 0) + 1
            per[a] = per.get(a, 0) + 1
        print(f'{year}-{(year + 1) % 100:02d} (season {sid}): {len(rows)} games, {len(per)} clubs, '
              f'{min(per.values())}-{max(per.values())} each, {rows[0][0]} .. {rows[-1][0]}', flush=True)
        out[str(year)] = {'games': rows, 'teams': teams}
        time.sleep(0.5)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    json.dump(out, open(OUT, 'w', encoding='utf-8'), separators=(',', ':'), ensure_ascii=False)
    print('wrote', OUT)


if __name__ == '__main__':
    main()
