# Testing

Three layers, from fast and synthetic to slow and real.

## Installer and engine

No game files needed. These run in CI.

```sh
go vet ./... && go test ./...
bash tests/test_install.sh
```

They cover install, a second install, uninstall, a second uninstall, an unknown executable, a change table that does not match, a foreign or damaged backup, a missing backup, a read-only game folder, two copies of one game in different Steam libraries, and finding each game through `libraryfolders.vdf`.

## Patched code

Runs the new machine code from the patched executable at its real addresses, outside the game, against fixed window sizes from 4:3 to 32:9.

```sh
bash tests/unit/run.sh /path/to/patched/Cq.bin.x86
```

It follows the call written at each patch site, so it also proves the sites point at the right code. It checks the centred UI frame and that the game's own viewport is restored afterwards, the mouse offset, the screen to UI conversion for bubbles and battle markers, and the visibility aspect. At 16:9 and narrower every routine must return the original value.

## Runtime

Runs the real game headless in gamescope with no sound, on a private copy of the game folder, settings and saves. Saves the game would send to Steam Cloud go to the private copy instead, and a run fails if the real cloud folder changes. A preloaded probe logs frame times, GL viewports, the camera matrices, the game clock and player position, and grabs frames on request.

```sh
CQ_RUNTIME="/path/to/SteamLinuxRuntime_soldier/_v2-entry-point --verb=run -- /path/to/SteamLinuxRuntime/scout-on-soldier-entry-point-v2 --" \
  bash tests/runtime/suite.sh "/path/to/Costume Quest" /path/to/original/Cq.bin.x86 /path/to/patched/Cq.bin.x86 \
  /path/to/save-copy /path/to/settings-copy /path/to/output
```

Each capture follows the same route: main menu, a virtual Xbox 360 pad pressing down twice, mouse hovers over the menu, loading a save, a short walk, and one battle. The suite captures vanilla 16:9 references at 2560x1440 and 1920x1080, vanilla 3440x1440, and the patched build at 2560x1440, 1920x1080, 3440x1440, 2560x1080 and 5120x1440, then checks:

| check | what it measures |
| --- | --- |
| hor_plus | camera horizontal scale matches the window aspect, no stretch |
| sim_view, sim_view_inverse | the visibility camera uses the window aspect when wider than 16:9 |
| ui_frame | the UI is drawn in a centred 16:9 viewport on wide windows, full window otherwise |
| menu_bars_black, world_fills_width | menus have black side bars, and most of the side area shows the world while walking |
| mouse_y, mouse_x | hovering a menu item at its drawn position selects it, edge positions included |
| controller_menu | the virtual pad moves the menu selection |
| runtime_sdl | the game loaded a current SDL2 |
| battle_markers | battle menu placement matches vanilla 16:9 pixel for pixel around the active character |
| battle_bars_black | the sides of the battle card are black, as at 16:9 |
| walk_speed | the player walks at the same speed as vanilla, within 2% |
| same_viewports, same_cameras | at 16:9 the patched build matches vanilla |

The vanilla 3440x1440 capture must fail these checks, which shows they detect the original problems.

When a patched capture fails, the suite captures it once more and prints it as flaky with the checks that failed the first time. A second failure fails the suite.

## Windows build

The Windows executable runs the same unit tests, once at its normal address and once loaded at 0x10000000 with its relocations applied:

```sh
bash tests/unit/run.sh /path/to/patched/Cq.exe
```

The runtime suite runs it under Proton in Steam's runtime, in a private user, mount and network namespace that hides the real Steam user data and the game's prefix, with a private copy of the prefix, settings and saves. A test `steam_api.dll` built from `tests/runtime/probe_win.c` stands in for Steam, keeps saves in the private folder, and offers the same socket commands as the Linux probe over TCP on localhost. Input comes from xdotool on the headless display and a hooked XInput pad.

```sh
CQ_PROTON=/path/to/Proton CQ_SLR=/path/to/SteamLinuxRuntime_4 CQ_PREFIX=/path/to/compatdata/115100 \
  CQ_CLOUD_DIR=/path/to/userdata/ID/115100/remote \
  bash tests/runtime/suite_win.sh "/path/to/Costume Quest" /path/to/original/Cq.exe /path/to/patched/Cq.exe \
  /path/to/save-copy /path/to/options.sav /path/to/output
```

It captures and checks the same sizes as the Linux suite, without the SDL2 check. A run fails if the real cloud folder or prefix changed. `CQ_SCENARIO` with `run_win.sh` runs one of the scenarios below.

## Scenarios

`tests/runtime/harness.py` drives the game through the probe's socket, one frame step at a time, with `run.sh` and `CQ_DRIVER`. Each scenario starts from a saved spot and asserts on game state at the given refresh rate:

| scenario | what it checks |
| --- | --- |
| battle, battle_block | battles run at the refresh rate, and block prompts take the right button |
| pause_hotplug, pad_late | one live device per controller, also after unplugging or connecting it later |
| stairs, house2 | the player climbs stairs smoothly, and a companion's steps on the stairs stay small |
| npc_route | characters on slow walks reach their mark |
| squirrel | a knockback volume moves the player once |
| menu_bars, costume_chooser | the side bars match each menu's backdrop |
| quit_to_menu | the side bars turn black on the main menu |

`tests/runtime/check.py` reads one capture, so a single run can be checked on its own. The harness also refuses to start without a headless display, muted audio and core dumps off, and fails a run if the game crashed, quit before its time, or changed the cloud save folder.
