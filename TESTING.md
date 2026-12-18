# Release checklist

Run on both Old and New 3DS with the **installed CIA** before
every release. Each line should end with the app or the 3DS behaving normally,
with no freeze and no exception screen.

## Leaving and closing

| Where | Do | Expect |
|---|---|---|
| Library, covers loading | HOME, wait 10s, resume | covers continue loading |
| Library, covers loading | HOME → Close | back to HOME Menu |
| Library | START | back to HOME Menu |
| Library, covers loading | close the lid, open it | still running, covers continue |
| In game | HOME, resume | game and sound continue |
| In game | HOME → Close | back to HOME Menu, memory card saved |
| In game | close the lid, open it | game paused while closed, continues |
| In game | menu → Exit to game list → START | back to HOME Menu |
| Pause menu open | HOME → Close | back to HOME Menu |

## Starting

**Do not launch shortcuts made with earlier test builds.** Installing BreadBox
doesn't replace those titles. In the updated library, open each game's Options,
choose **Home Menu shortcut** → **Save changes**. Wait for **Home Menu shortcut
updated** before opening the tile. If the game is missing, leave its tile unused.

| Do | Expect |
|---|---|
| First start with no config.ini | library or folder browser, no crash |
| Start a game from the library | game runs with sound |
| Add one new Home Menu shortcut, close BreadBox and open the new tile | BreadBox starts that game. Check the shortcut log for a matching process limit and expected value (126976K on New, 81920K on default Old, 65536K on fallback Old). |
| Start a multi-disc game, swap discs in the menu | next disc boots |
| Save postcard, load postcard | game continues from the save |

## Performance spot checks

Compare equivalent settings and heavy gameplay scenes against the accepted baseline.
Judge Old 3DS by the 13-heavy-scene mean; investigate any game more than about
1% slower. Record game speed and rendered picture rate separately with frameskip
Off and Auto. Do not infer hardware performance from emulator timing.

## Core housekeeping

The core and required dependencies are committed directly under `core/`.
Use `make clean && make -j16` for a clean build; do not apply/regenerate patches.
For file removal or build housekeeping, compare allocated ELF sections with a
clean baseline using the same toolchain and `SOURCE_DATE_EPOCH` (the core logs
`__DATE__`/`__TIME__`). Unchanged bytes and addresses avoid Old 3DS code-layout
regressions. See [building and testing](docs/building.md).
