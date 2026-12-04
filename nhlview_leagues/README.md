# nhlview_leagues

Lets **NHLView NG** open and edit NHL Legacy (NHL 14-era) rosters that use leagues **16-31**, for
example rosters made with the NHL Legacy native port's "more leagues" option.

Stock NHLView NG only knows leagues 0-15. A roster with a team in league 16 or higher crashes it on open:

    Access violation at address ... in module 'nhlviewng.exe'. Read of address 00000010.

With this mod, NHLView shows leagues 16-31 in the League box, with their own conferences and divisions.
`nhlviewng.exe` itself is not changed.

## Install

1. Copy `version.dll` and `nhlview_leagues.ini` into the NHLView NG folder (next to `nhlviewng.exe`).
2. Start NHLView as usual.

`nhlview_leagues.log` appears next to the exe and says whether the patch went in. Delete `version.dll`
to uninstall.

Works with the NHLView NG build of 2022-11-12 (the current download). Any other build is left alone
(the log says so).

## Names, conferences and divisions

Edit `nhlview_leagues.ini` and restart NHLView.

```ini
[leagues]
22 = My League

[league 22]
conference 50 = West
division 51 = Division A      ; divisions belong to the conference above them
division 52 = Division B
conference 53 = East
division 54 = Division C
```

The numbers must be the ones the roster's teams use in their conference and division fields (0-63).
Otherwise NHLView shows empty Conference / Division boxes for those teams. `tdb_league_swap.py` prints
the sections for a roster (Python 3, raw `.db` roster):

    python tdb_league_swap.py nhlview-ini roster.db

A league without a section gets one conference and one division with id 48, like the stock
"User Custom" league.

## How it works

NHLView is a 32-bit Delphi program, packed with UPX. Windows loads `version.dll` from the program's
folder before the system one, so this DLL is loaded at start. It passes every `version.dll` function
through to the real system DLL.

NHLView builds one league list per game version, with each league stored at list position = league
id. The DLL adds a call at the end of the newest list's builder, right after it adds EASHL (15). That
call appends leagues 16-31, each built the same way the stock code builds "User Custom", using
NHLView's own constructors.

The program is still packed when the DLL loads, so the code to patch isn't in memory yet. The DLL
watches UPX's import lookups and wraps `CreateWindowExW`. NHLView's first window comes up after
unpacking and before any roster can be opened, and that first call applies the patch.

All of it is in `nhlview_leagues.c`, with the addresses it uses at the top.

## Build

Visual Studio 2022 or Build Tools with "Desktop development with C++": run `build.cmd`. That writes
`out\version.dll` (32-bit, no runtime DLLs needed).

## License

MIT (see LICENSE). NHLView NG is by Artem Khassanov and is not included.
