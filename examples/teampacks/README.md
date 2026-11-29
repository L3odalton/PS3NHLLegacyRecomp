# Team pack examples

`KHL Proof of Concept/` is a complete team pack: a new league (id 22) with 23 KHL clubs, two
conferences, four divisions and 616 players. It plays in Play Now and in Season. How it is
built, key by key, is in the header of
[`USRDIR/teampacks/khl.ini`](KHL%20Proof%20of%20Concept/USRDIR/teampacks/khl.ini). The full
guide is [docs/TEAMPACKS.md](../../docs/TEAMPACKS.md).

**Logos are not in this repository.** Club crests are the clubs' trademarks, so the repository
has only the text files. To get logos:
1. Collect one image per club, named after its `abbr` (`SKA.png`, `CSKA.png`, ...), in a folder.
2. Build the logo files with your own install's `cache.big`:

   ```bat
   python tools\nhl_teampack_logos.py --cache "<install>\USRDIR\cache.big" --ini "examples\teampacks\KHL Proof of Concept\USRDIR\teampacks\khl.ini" --logos <your image folder> --out "examples\teampacks\KHL Proof of Concept\USRDIR"
   ```

If you have no images, delete the `art =` lines from `khl.ini`. Each team then uses its source
club's logos.

To use the pack, drop the `KHL Proof of Concept` folder (or a zip of it) on the launcher and
enable it under MODS.

## Example League

`Example League/` is a pack made without any real club's look: league 23 with 16 invented clubs
and 320 invented players, no `source =`. The game dresses them in plain uniforms of each team's
`color` and writes those placeholder files into the mod on its first start. It can be on
together with the KHL pack. Its placeholder logos (a disc in the team colour with the
abbreviation) are not in the repository either. Make them with the same tool, without `--logos`:

```bat
python tools\nhl_teampack_logos.py --cache "<install>\USRDIR\cache.big" --ini "examples\teampacks\Example League\USRDIR\teampacks\example.ini" --out "examples\teampacks\Example League\USRDIR"
```

## Existing teams: equipment colours, jersey names, team texts

These two inis are made from your own roster, so they are not here. The tools write them:
- `tools/nhl_equipment_ini.py`: glove / helmet colours of every NHL jersey setup, plus each
  jersey's select-screen name.
- `tools/nhl_teams_ini.py`: each NHL team's city, name, abbreviation, menu lines, conference,
  division and two colours.

See docs/TEAMPACKS.md section 7.
