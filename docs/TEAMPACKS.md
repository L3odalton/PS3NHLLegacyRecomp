# Team packs: adding leagues and teams

NHL Legacy has 252 team slots and 16 leagues, and both are full in the stock game. NHL Legacy
Native raises both limits:
- team slots 252-510 are free for new teams;
- league ids 22-31 are free for new leagues.

A **team pack** is a mod that uses that room. It is a text file listing a league and its teams,
plus optional player lists and logos. It does not edit your roster file: the teams are added in
memory as the game loads a roster.

The worked example is the **KHL Proof of Concept** in
[`examples/teampacks/KHL Proof of Concept/`](../examples/teampacks/KHL%20Proof%20of%20Concept/).
It has 23 KHL clubs in a new league 22, in two conferences and four divisions, with 616 real
players, its own logos, and a full Season with standings and playoffs. Each club borrows a real
club's uniforms (`source`).

The second example, **Example League**
([`examples/teampacks/Example League/`](../examples/teampacks/Example%20League/)), borrows nothing.
Its 16 invented clubs are in league 23, in two conferences without divisions, and have 320
invented players with ratings. They wear plain uniforms in their own colours, with placeholder
logos. Both packs can be on together.

Start from a copy of whichever is closer to what you want.

What works with a pack league:
- **Play Now:** the league appears in the league cycler after Custom Teams.
- **Season:** pick it under *League type*. You get a generated schedule, standings with clinch
  letters, and the NHL playoff format.
- **Rosters and Season saves** keep the pack teams.

Not yet: Be a GM, Be a Pro and the online modes. Their pack leagues have no schedule or group tree.

---

## 1. Folder layout

```
<Your Mod>/
  README.txt                               optional: for the people who download it
  USRDIR/
    teampacks/
      <anything>.ini                       the league and its teams (section 2)
      <anything>.csv                       optional: the teams' own players (section 4)
    fe/ion/artassets/
      teamlogos/t<art>.big                 optional: logos (section 5), five files per team
      teamlogossmall/s<art>.big
      teamlogoswide/w<art>.big
      teamlogoscalendar/c<art>.big
      teamlogosdynasty/d<art>.big
```

To install, drop the folder (or a zip of it) on the launcher and enable it under **MODS**. The
launcher copies `USRDIR` over the game's own when you press PLAY, without changing the game's
files. Turning the mod off removes the teams again.

Things to know about how packs load:
- All `.ini` and `.csv` files in `teampacks` load, in file-name order. Several packs can be
  enabled together, as long as their slots, abbrs and league ids don't collide.
- The game reads the launcher's *staged* copy of the folder
  (`<install>\data\hdd0\game\BLUS31540\USRDIR\teampacks`). After you edit a file in the mod
  folder, press PLAY from the launcher (it re-stages) rather than starting the exe directly.
- The game log (`<install>\logs\<date-time>.out.log`, written by the launcher on every PLAY)
  reports every pack:
  - `[boot] team packs: ...` with the files, teams and slots;
  - `[teams] groups: ...` with the Season groups;
  - `[teams] season: league 22 schedule ...` with the games;
  - a line for every team or player it had to skip, with the reason.

## 2. The pack file (`.ini`)

```ini
[league]
id   = 22
name = KHL

[team]
slot       = 252
source     = 39          ; Hartford Wolf Pack: players, jerseys, arena, strategy
league     = 22
city       = St. Petersburg
name       = SKA St. Petersburg
abbr       = SKA
short      = SKA
art        = 430
conference = Western Conference
division   = Bobrov Division
```

File syntax:
- One `key = value` per line.
- `;` or `#` starts a comment, anywhere on a line, so names can't contain those two characters.
- Keys and section names are not case sensitive.
- Repeat `[team]` once per team.
- UTF-8 is fine, but menus only show the characters the game's fonts have. Latin letters are
  safe.

### `[league]`

| Key | Value |
|---|---|
| `id` | 22-31. Ids 0-21 are the game's own leagues and league groups (NHL 0 ... EASHL 15, then CHL, United States, Russia, Rest of World, HUT, Legends). |
| `name` | The name in menus, up to 30 characters. A name set in `league_names` under `[game]` in `nhl_settings.ini` wins over the pack's. |
| `ice_ads` | The stock league whose centre-ice ads the pack's rinks show: 0-15 (0 NHL, the default; 1 AHL). Leagues past 15 have no ads of their own. |

A league needs at least 2 teams to show up.

### `[team]`

| Key | Needed | Value |
|---|---|---|
| `slot` | yes | The team's id: 252-510, **never 255**. The game reads 255 as "no team", and that slot shows as Hockey Ultimate Team. Each slot may be used once across all packs. |
| `name` | yes | The full name ("SKA St. Petersburg"). |
| `abbr` | yes | A unique abbreviation. It is the key of every name lookup the game makes (`NHLTeamName_<abbr>`, `TEAMLINE1_<abbr>`...) and the name of the logo PNG for the logo tool. It must not match any other team's abbr, stock teams included. |
| `source` | no | An existing roster slot to copy. The new team copies that team's players, jerseys, arena, equipment, strategy and ratings. Default: the `source =` under the pack's `[league]`, else slot 39 (Hartford Wolf Pack). |
| `league` | should | The league id (default 22). |
| `city` | should | The city. Season's team lists sort by it. |
| `short` | no | The 3-letter scoreboard and box-score abbreviation (default: `abbr`). |
| `art` | no | The logo art id, 422-511 (section 5). Default: the source team's logos. |
| `color` | no | Plain uniforms in this colour, as `RRGGBB` hex without `#` (`#` starts a comment), e.g. `color = 1F4E9A`. Default for a team without its own `source`: `E0E0E0` (light grey). Needs `art`. |
| `line1`, `line2` | no | The two lines of the team's menu label, small and big ("St. Petersburg" / "SKA"). Default: the name, split after the city. |
| `conference` | no | Season: the team's conference. |
| `division` | no | Season: its division inside that conference. |
| `color1`, `color2` | no | The team colours used in menus and banners, `R, G, B` (each 0-255). Default: the source team's. The KHL example uses the two main colours of each club's logo. |

#### Choosing a `source`

The pack team borrows the source club's in-game art: uniform and helmet textures, socks,
centre-ice logo and banners. The pack's own art id only covers the menu logos, unless the mod
ships its own rendering files for that art id (`USRDIR/rendering/sock/sock_0_<art>_4_cm.rpsgl`
and so on). Each file the mod ships is used; only the missing ones are borrowed.

A whole pack can share one source: put `source = <slot>` under `[league]`. Teams without their
own `source` use it.

**Plain uniforms.** A team without its own `source`, or with `color =`, doesn't wear the source
club's uniforms. The port makes plain placeholders from them instead (the team needs an `art` id):
- jersey, pants, socks, helmets, gloves and pads: one flat colour (`color`, default light grey);
- jersey numbers: black or white, whichever reads on that colour;
- centre-ice logo: none.

The normal and specular maps stay, so the cloth still has its folds. Any file the mod ships
itself for the art id is used as it is, so a mod can start plain and add real art file by file.

Use a club whose art id has three digits, like the pack's own art ids: AHL, DEL, Swiss, SHL or
Extraliga clubs, as in the example. National teams and the NHL's own clubs don't have one and
don't work as sources.

The KHL example pairs each club with a European or AHL club of similar colours (the comment
after each `source =` names it). Its players are replaced by the `.csv`; the jerseys stay the
source's.

The copied roster is trimmed to a game lineup, 18 skaters and 2 goalies, and all of them are
dressed. If the source has no line assignments, the team gets default lines by position.

## 3. Season: conferences, divisions, schedule, playoffs

**Groups.**
- Teams with the same `conference` text form a conference.
- Teams with the same `conference` and `division` text form a division inside it.
- If a conference has divisions, every one of its teams needs one. Otherwise the log says so
  and the league falls back to a single table.
- Without any `conference`, the league is one table.
- All packs together have room for **15 groups**, counting each league, each conference and
  each division. The KHL uses 7: the league, 2 conferences and 4 divisions.
- Per league, the limits are 8 conferences and 16 divisions.

**Schedule.** The schedule is generated from the team list:
- a round robin, repeated until each team plays about 68 games (23 teams give 66);
- home and away swap every cycle;
- one round per date, from 3 September to 25 February.

A league can have up to 32 teams in Season.

**Rules and settings.** A pack league uses the NHL's rules and *League type* defaults: period
length, trades, the salary cap screens and so on.

**Standings and playoffs** use the NHL format: 16 teams.

| Your groups | Who makes the playoffs |
|---|---|
| Conferences and divisions | The top 3 of each division plus the 2 best other teams in each conference (wild cards) |
| Conferences only | The top 8 of each conference |
| Neither | The top 16 |

The standings show clinch letters (computed by the port, because the game's own calculation
doesn't know pack leagues):

| Letter | Meaning |
|---|---|
| X | Clinched a playoff spot |
| Y | Clinched the division |
| Z | Clinched the conference |

The champion screen still says "Stanley Cup". That is the game's own text.

Season mode is one season long, as in the stock game.

## 4. Players (`.csv`)

Without a `.csv`, a pack team plays with its source club's players. A `.csv` in `teampacks`
gives teams brand-new players instead:

```
team,no,first,last,pos,shoots,age,country,role
CSKA,30,Ivan,Fedotov,G,L,29,Russia,
CSKA,77,Mikhail,Grigorenko,C,L,32,Russia,C
```

| Column | Value |
|---|---|
| `team` | The team's `abbr` from the `.ini` |
| `no` | Jersey number, 0-99 |
| `first`, `last` | Name, in Latin letters |
| `pos` | `C`, `LW`, `RW`, `D`, `G`; `F` = any forward (takes the source player's spot) |
| `shoots` | `L` or `R` (for a goalie: the catching hand) |
| `age` | Age in the game's current season |
| `country` | A name (Canada, United States/USA, Russia, Finland, Sweden, Czechia, Slovakia, Germany, Switzerland, Latvia, Belarus, Kazakhstan, Denmark, Norway, Austria, France, Italy, Slovenia, Ukraine, Estonia, Lithuania, Poland, Great Britain, China, Japan, Korea) or the game's country number |
| `role` | `C` = captain, `A` = alternate, empty = none |
| `ovr` | Optional: the overall the game shows, 40-99. The player keeps the template player's strengths, shifted up or down to this overall. Empty = the template's ratings. |

How the game uses them:
- Lines starting with `;` or `#` are comments.
- A first line starting `team,` is skipped.
- Each player becomes a new player in the roster. The player tables have room for about 1,200.
- Ratings, equipment and contract are copied from a player of the source club (ratings moved to
  `ovr` when it is given).
- The face is one of the game's generic faces, and there is no commentary name or portrait.
- The first 6 D, 12 forwards and 2 goalies are dressed. Up to 17 more skaters and 3 goalies are
  reserves.

The KHL rosters in `khl_players.csv` come from Wikipedia's team articles ("Current roster"),
CC BY-SA 4.0.

## 5. Logos

Each team needs five logo files, named after its `art` id:

| File | Where the game shows it |
|---|---|
| `teamlogos/t<art>.big` | Big crest: menus, scoreboard |
| `teamlogossmall/s<art>.big` | Small crest: lists |
| `teamlogoswide/w<art>.big` | Wide backdrop: team select |
| `teamlogoscalendar/c<art>.big` | Calendar icon |
| `teamlogosdynasty/d<art>.big` | Franchise screens |

Art ids 422-511 are free. Ids from 512 up overrun a game table and corrupt memory at the matchup
screen.

`tools/nhl_teampack_logos.py` makes all five from one image per team:

```bat
python tools\nhl_teampack_logos.py --cache "<install>\USRDIR\cache.big" --ini "<mod>\USRDIR\teampacks\khl.ini" --logos <folder with SKA.png, CSKA.png, ...> --out "<mod>\USRDIR"
```

- Name each image `<abbr>.png` (or `.jpg`) and use a large, square-ish crest.
- Each output file is a copy of the game's own Boston file, read from your install, with the
  picture swapped. No game file is shipped.
- A white background that touches the image's border is made transparent.
- The files are compressed so they stay under the game's logo buffer.
- `logo_preview.png` shows all of them.
- The tool needs Python with `numpy` and `Pillow`.
- **No image?** A team without one gets a placeholder logo: a disc in its `color` with its `abbr`
  on it. Leave out `--logos` and every team gets one; the Example League pack is made this way.
  Add images later and run the tool again.

## 6. Uniform files for plain teams

A team with `color` (or without a `source`) gets plain placeholder uniforms. The game makes them
from the default club's files and, at the first start with the pack on, writes them into the mod
that holds the pack (`USRDIR/rendering/...`, about 21 files per team: jersey, name plate, pants,
socks, logos, puck, banner, centre ice, goalie helmet). From then on they are your mod's files:

- **Edit or replace any of them** to make real uniforms. Edited files are never overwritten.
- **Change a team's `color`:** the files you have not edited are remade in the new colour.
- **Delete a file** (say the puck) to use the game's stock one: it stays deleted.
  `teampacks/<pack>.uniforms.txt` lists what the game wrote; delete a file's line there to get the
  placeholder back.

These files come from the game's own files, so a pack you share needs only its `.ini` and `.csv`:
the game writes them again on each player's PC.

## 7. Glove and helmet colours (any team, NHL too)

Any `teampacks/*.ini` can hold one block per setup:

```ini
[BOS Home Reebok Helmet]      ; team abbr, setup, era, item
main  = 27, 27, 27            ; R, G, B, each 0-255
strap = 27, 27, 27
logo  = 255, 255, 255

[BOS Home Reebok Gloves]
main          = 27, 27, 27
middle        = 27, 27, 27
middle piping = 255, 184, 28
wrist logo    = 255, 255, 255
```

- **Zones:** helmet `main`, `strap`, `logo`. Gloves `main`, `middle`, `middle piping`,
  `thumb piping`, `lower cuff`, `wrist main`, `wrist logo`, `thumb`, `extra piping`. Colours are
  `R, G, B` (each 0-255), or hex `RRGGBB` without `#`. A zone you leave out keeps its colour.
- **Setup:** `Universal` (equipment variant 0: what every jersey without its own row wears), the
  team's jersey name (`Home`, `Away`, `Alt`, `2006-07 Home`, `2006-07 Away`, `2006-07 2nd Home`,
  `Vintage`), or `Variant N` = jersey variant N (jersey `style_art_N`) when a team has two jerseys of
  one name or a jersey you added. Leave it out to set every setup. In the game's table jersey
  variant N wears equipment variant N + 1; the blocks take care of that.
- **Era:** `Reebok` (modern jerseys) or `90s` (CCM / retro); leave it out for both.
  `[BOS Gloves]` sets every Boston glove; `[BOS Home Gloves]` the home gloves of both eras.
- More specific blocks win: team, then era, then setup, then setup + era.
- Every glove brand of a setup gets the colours you change. Zones you list unchanged leave each
  brand's own colours alone.
- A jersey with no row of its own wears the Universal colours; it gets its own row (a copy of
  Universal) the first time you change one of its colours. That needs room in the equipment table, which a team pack provides;
  without one the log says the change was not applied.
- Pack teams take the same blocks, on top of their plain `color`.

**All NHL teams at once:** start the game once (it writes the roster it loads to
`%TEMP%\NHLLegacy_t32\roster_loaded.db`), then

```
python tools/nhl_equipment_ini.py "<mod>/USRDIR/teampacks/nhl_equipment.ini"
```

writes a block for every setup of every NHL team with that roster's current colours, the jersey
named in a comment beside each (`style_art_variant`). Edit only what you want; untouched blocks
change nothing. Run it again later: your colours and your own blocks are kept. `--all` covers every
team, not only the NHL.

### Jersey names

The name the jersey select screen shows, per jersey, the same way:

```ini
[BOS Vintage Reebok Jersey]   ; team abbr, jersey, era, "Jersey"
name = Winter Classic
```

- The jersey is one of the setups above except `Universal`. `Variant N` names exactly one jersey; a
  name like `Alt` names every jersey of that name in the era.
- An empty or missing `name` keeps the game's own name. Up to 63 characters; `;` and `#` start a
  comment, so they can't be used in a name.
- Works for pack teams' jerseys too.
- The generator writes a `Jersey` block above each setup's helmet and gloves. Each time the game
  shows a jersey's own name, the port notes it in `%TEMP%\NHLLegacy_t32\jersey_names_seen.txt`, and
  the next run of the tool puts it in that block's comment (`the game calls it: ...`).

### Short form: the jersey's id

Every jersey has an id like `1_12_2`, the same numbers as its texture file
(`fe/ion/artassets/jerseys/jersey_1_12_2.big`):

| Part | Means |
|---|---|
| `1` | era: `1` = Reebok (modern), `0` = 90s (CCM / retro) |
| `12` | the team's art number |
| `2` | which of the team's jerseys |

Use it instead of team, jersey and era:

```ini
[1_12_2]          ; the jersey's name (same as [1_12_2 Jersey])
name = Reverse Retro

[1_12_2 Helmet]   ; the helmet worn with that jersey
main = 200, 16, 46

[1_12_2 Gloves]   ; the gloves worn with that jersey
main = 200, 16, 46
```

- `jersey_1_12_2` works too, the texture's file name as it is.
- The game log says whose jersey each one is: `[teams] [1_12_2] = FLA home jersey, Reebok era`.
  An id the roster doesn't have is logged and skipped.
- `tools/nhl_equipment_ini.py` writes every jersey this way, with whose jersey it is in a comment
  (`[1_12_3 Jersey]  ; FLA Home jersey, Reebok era`). Run it over a file made by an older version:
  your names and colours move to the new blocks.
- The long form (`[FLA Home Reebok Jersey]`) still works.

### Existing teams: names, conference, colours

Any `teampacks/*.ini` can change a team that is already in the roster, an NHL team for example:

```ini
[BOS Team]                    ; BOS = the team's key (its art abbreviation)
city       = Boston
name       = Boston Bruins
abbr       = BOS              ; the abbreviation the game shows
line1      = BOSTON           ; menu lines, small / big
line2      = BRUINS
conference = Eastern          ; Eastern / Western
division   = Atlantic         ; Atlantic / Metropolitan / Central / Pacific
color1     = 221, 155, 38     ; the team colours, R, G, B (0-255)
color2     = 35, 31, 32
```

- The key in the header never changes: the team's logos and art are found by it. `abbr` only
  changes what the game shows.
- A text left empty, or left out, keeps the game's own text. A value equal to the roster's
  changes nothing.
- Conference and division also accept the game's numbers (Western 1, Eastern 2; Pacific 3,
  Central 4, Atlantic 5, Metropolitan 6). Moving a team changes its standings and playoff group; a
  Season started before keeps its schedule.
- Pack teams set their colours in `[team]` with `color1` / `color2` (section 2).

**All NHL teams at once:** `python tools/nhl_teams_ini.py "<mod>/USRDIR/teampacks/nhl_teams.ini"`
(start the game once first). Conference, division and colours come from the roster the game
loaded last. The texts come from what the game has shown: the port notes each team text in
`%TEMP%\NHLLegacy_t32\team_text_seen.txt` as menus show it. A text the game hasn't shown yet
stays empty, with the roster's value in the comment. Browse the team menus and run the tool
again to fill them; your own values are kept.
## 8. Saves and compatibility

- A roster saved with a pack on contains the pack teams, and when loaded with the pack on, they
  are kept as saved. Load that roster with the pack on, and keep a copy of any roster you also
  use without the pack.
- Season saves of a pack league need the pack on to load.
- 32-team saves (Puck Peak's 32-team patch, launcher **GAME PATCH** page) load only with
  32 teams on, and saves made without it load only with it off.
- Pack rosters are not RPCS3 or PS3 compatible: slots past 251 and league ids past 15 need this
  port.

## 9. Checklist for a new league

1. Copy an example folder (KHL, or Example League), rename it, and rename its `.ini` and `.csv`.
2. Pick a free league id (22-31) and a free slot range (252-510, skipping 255).
3. For each team, fill in:
   - `slot`, `league`, `city`, `name`;
   - a unique `abbr` and a `short`;
   - an `art` id (422-511);
   - either a `source` (wear that club's uniforms) or a `color` (plain uniforms);
   - for Season, `conference` / `division`.
4. Optional: a `.csv` of players (with `ovr` for ratings).
5. Run `nhl_teampack_logos.py` (with a logo folder, or without one for placeholders).
6. Enable the mod in the launcher and press PLAY. Check the log's `[boot] team packs` and
   `[teams]` lines.
7. In the game:
   - Play Now: cycle to your league;
   - Season: League type, your league, Select Team.

---

How it works inside: LOCAL_PATCHES #332 (league ids 22-31), #333 (team slots past 252, packs,
players, logos), #334 (pack leagues in Season), #335 (groups, standings, clinch letters, save
conversion), #336 (optional source, plain uniforms, ratings, placeholder logos, uniform files in the mod), #337 (glove / helmet colours). The code is in `nhl/port/nhl_roster.cpp` (packs), `nhl_groups.cpp` (Season groups,
clinch letters) and `nhl_t32.cpp` (league tables), plus the `[NHL-332..335]` hooks that
`tools/nhl_hooks.py` puts into the lifted code.
