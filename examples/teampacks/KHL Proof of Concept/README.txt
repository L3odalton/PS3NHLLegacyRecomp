KHL Proof of Concept -- a team pack for NHL Legacy Native
=========================================================

What it is
----------
A new league, "KHL" (league id 22), with 23 KHL clubs in new team slots 252-254 and 256-275.
Every club has its own name, abbreviation and logos, and plays with its real players.

The league is in two conferences (Western, Eastern) and four divisions (Bobrov, Tarasov,
Kharlamov, Chernyshev). The division lists are approximate.

It is also the worked example of a team pack: copy it to make your own league. Every key is
explained at the top of USRDIR/teampacks/khl.ini. The full guide is docs/TEAMPACKS.md in the
NHL Legacy Native repository.

Where to play it
----------------
- Play Now: the KHL is in the league cycler after Custom Teams.
- Season: League type KHL, then Select Team.
  - A 66-game schedule (3 Sep - 25 Feb).
  - Standings by division, with X / Y / Z clinch letters.
  - 16-team playoffs in the NHL format.
  - The champion screen still says "Stanley Cup" (the game's own text).
- Not in Be a GM or Be a Pro (they don't support pack leagues yet).

Install
-------
1. Drop the zip (or this folder) on the launcher.
2. Enable it under MODS.
3. Play.

Nothing in the game folder is changed, and turning the mod off removes the teams again.

Keep the mod on to load anything you saved with it: a roster saved with the KHL in it, or a KHL
Season.

What is in it
-------------
USRDIR/teampacks/khl.ini
    The league and its 23 teams:
    - slot, name, city, abbreviation, logo art id;
    - conference and division;
    - the existing club each team copies jerseys, arena and strategy from (a European or AHL
      club; its name is in the comment after "source =").
USRDIR/teampacks/khl_players.csv
    616 players: number, name, position, hand, age, country, captain.
    From Wikipedia's team articles ("Current roster" sections), licensed CC BY-SA 4.0.
    Vityaz Podolsk has no roster there and keeps its source club's players.
USRDIR/fe/ion/artassets/teamlogos*/
    The five logo files of each team (art ids 430-452), made with
    tools/nhl_teampack_logos.py from one image per club.

The jerseys and arenas are the source clubs', not the KHL's. Ratings come from the source
club's players.
