# Developer documentation

For people changing BreadBox. Build and test steps are in
[building.md](../building.md); the release checklist is [TESTING.md](../../TESTING.md);
[code-map.md](code-map.md) maps the code.

| Page | Topic |
|---|---|
| [new-system.md](new-system.md) | Adding a system, step by step |
| [system-layer.md](system-layer.md) | The system interface (`bb_system.h`) every system plugs into |
| [libretro-host.md](libretro-host.md) | The shared libretro host and runner |
| [save-service.md](save-service.md) | Battery files, postcards, Continue, Undo and the pause menu |
| [gb-memory.md](gb-memory.md) | The Game Boy core's per-launch memory arena, its bound and its failure path |
| [loadable-core.md](loadable-core.md) | The Game Boy and NES cores as images loaded into the executable arena (keeps the shipping layout) |
| [../building.md](../building.md) | Building, testing and layout gates |
| [../gba-save-safety.md](../gba-save-safety.md) | Game Boy Advance save files, slots and their life cycle |
| [../settings.md](../settings.md) | The settings contract the menu is tested against |
| [../theme-authoring.md](../theme-authoring.md) | Building custom themes, fonts, icon packs and 3D rooms |
| [../widescreen.md](../widescreen.md) | Adding or reviewing a PlayStation widescreen fix |
| [../auto-update.md](../auto-update.md) | How updates work, and publishing a release |
| [../data-pack.md](../data-pack.md) | Data packs for cheat lists, game settings and cover presets |
| [../cheat-data.md](../cheat-data.md) | Bundled cheat lists, license and rebuild steps |
| [../gba-covers.md](../gba-covers.md) | Game Boy Advance box art matching and its data source |
| [dev-control.md](dev-control.md) | The opt-in remote control and input recorder used for tests on a console |

The room's models and textures are rebuilt with the tools in
[tools/room/](../../tools/room/README.md).
