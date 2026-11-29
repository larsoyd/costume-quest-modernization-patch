# <p align="center">Costume Quest Modernization Patch</p>

<p align="center"><b>A Patch Set for Double Fine's Costume Quest (2011)</b></p>

<table align="center">
  <tr><td align="center">
    <img src="docs/screenshot-5120x1440.jpg" alt="Costume Quest exploring at 5120x1440@180Hz" width="560">
    <br>
    <b>Resolution: 5120x1440 - Refresh Rate: 180Hz</b>
  </td></tr>
</table>

<p align="center">
  <a href="https://github.com/larsoyd/costume-quest-modernization-patch/actions/workflows/ci.yml?query=branch%3Amain"><img src="https://github.com/larsoyd/costume-quest-modernization-patch/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI"></a>
</p>

The Costume Quest Modernization Patch or the Costume Quest Ultrawide Fix is a binary patch for [Costume Quest](https://www.pcgamingwiki.com/wiki/Costume_Quest) (Steam) on **Linux** and **Windows (TODO)** that makes it play properly on modern systems. 

The main features of the patch is to repair the broken HUD on screens wider than 16:9, such as 2560x1080, 3440x1440 and 5120x1440. This also includes additions & tweaks of various elements so that the game works as expected on ultrawides like extending the dimming behind the inventory screen, resizing the border around the battle screen and much more. It also makes controllers work on Linux and fixes the game's hard limit on 30 fps so it runs at your screen's refresh rate. 

Aside from the main feature, there has also been various bug fixing. While most relate to the removal of the FPS limit, there is also a fix for one bug that has probably existed in the game since release. There appears to be a particle loading bug that cause hitches when loading  new area with new lighting and weather effects. This bug may be behind many of the mysterious hitches occurring throughout the game. My fix reduces the lag of these areas by 81%. Read more about how it and everything else works here: [docs/how-it-works.md](docs/how-it-works.md), and how the patch is tested in [docs/testing.md](docs/testing.md).

This is an unofficial fix. It ships no game code or assets. The installer only changes the game executable you already have from Steam and keeps a backup of the original. It can be undone with the uninstaller or by verifying the game files in Steam.


---

## What it fixes

- Menus, the HUD and the pause screen in a centred 16:9 frame instead of cropped.
- Mouse hover and clicks land on the menu item under the pointer.
- Speech bubbles and battle menus stay on their character.
- Black side bars around the battle card, as at 16:9.
- The menu side bars show the backdrop of the menu that is open.
- What the game counts as on screen matches the wider view.
- Game logic and drawing run at the refresh rate of the game's display mode, from 30 to 240 Hz, at the original game speed.
- No more freeze of up to a fifth of a second when the weather and lighting change between areas, such as on the way to the carnival or the corn maze.
- The game uses Steam's current SDL2 instead of the outdated copy it ships with, so controllers work, including one plugged in while the game runs. Resolutions saved with the old SDL2 still apply.

On a 16:9 or narrower screen the interface is unchanged. The frame rate, controller and freeze fixes apply at every size.

## Requirements

- Costume Quest from Steam (app 115100, build 81338), the native **Linux** version.
- A 64-bit Linux desktop.

Costume Quest 2 and the Windows version are not supported yet.

The fix only works with this executable, which the installer checks:

| file | checksum |
| --- | --- |
| original `Cq.bin.x86` sha256 | `8a2067b258523b6496c4b8af8d99e82e6fb5fc097b56321f4274f5405e8c1a33` |
| patched `Cq.bin.x86` sha256 | `c836cac77418673e8aa65ceb059579d079d0fa53b12e60052a590ac01e3d7078` |

If the installer refuses your copy, verify the game files in Steam and try again. A game patched by an earlier release is updated in place from the backup.

## Install

The installers are on the [releases page](https://github.com/larsoyd/costume-quest-modernization-patch/releases). The game must not be running.

Download `CostumeQuest-ModernizationPatch-1.1.0.run`. A downloaded file is never marked as a program, so mark it in your file manager (Properties > Permissions) or run:

```sh
chmod +x CostumeQuest-ModernizationPatch-1.1.0.run
./CostumeQuest-ModernizationPatch-1.1.0.run
```

It asks for two things:

- The game folder. It fills this in when the game is in the default Steam library, otherwise use Browse.
- The resolution and refresh rate. They are filled in from your main screen. Leave the size empty to keep the game's own settings. The game has to have been started once so it has saved its settings.

It puts a small tool and an uninstaller in `~/.local/share/costume-quest-modernization-patch`, then:

1. Checks the checksum of `Cq.bin.x86`. It stops if the file is a version it doesn't know.
2. Copies the original to `Cq.bin.x86.cqmod-original` and checks the copy.
3. Builds the patched file next to the game, checks its checksum and moves it into place.
4. Writes the resolution and refresh rate to the game's settings and keeps the previous ones.

The release also has `CostumeQuest-ModernizationPatch-linux.tar.gz` with the same tool for a terminal:

```sh
tar xf CostumeQuest-ModernizationPatch-linux.tar.gz
cd CostumeQuest-ModernizationPatch
./cq-modernize install
```

It finds the game in your Steam libraries, including extra library folders and Flatpak Steam. Add `--game-dir` with the game folder if it finds more than one copy or none.

## Resolution and refresh rate

The game keeps its display settings in `~/.local/share/doublefine/costumequest/options.sav`. The config command shows or changes them without starting the game:

```sh
./cq-modernize config
./cq-modernize config --resolution 3440x1440 --refresh 144 --vsync on
./cq-modernize config --restore
```

Use a refresh rate your screen offers at that resolution, as the game lists it. It also sets how often the game updates. The first change keeps a copy of your previous settings, and `--restore` puts it back.

## Uninstall

Run `~/.local/share/costume-quest-modernization-patch/uninstall-modernization-patch` and choose to remove everything. With the command line tool, run `./cq-modernize uninstall`, and `./cq-modernize config --restore` if you changed the settings with it.

Either way the original executable and your previous settings come back. If the backup is gone, Steam can restore the original with Properties > Installed Files > Verify integrity of game files.

## Without the tool

The same patch as a shell script, with nothing to install:

```sh
git clone https://github.com/larsoyd/costume-quest-modernization-patch
cd costume-quest-modernization-patch
./install.sh
./uninstall.sh
```

`install.sh` takes `--game-dir` like the tool.

## Troubleshooting

- `refused: unknown executable`: the game is a different build, or something else has changed it. Verify the game files in Steam and try again.
- `refused: no supported game found`: add `--game-dir` with the folder that contains `Cq.bin.x86`.
- `refused: backup ... is not the original`: there is already a different file called `Cq.bin.x86.cqmod-original`. Move it somewhere else and run the installer again.
- The game starts at 1280x720: the saved resolution or refresh rate isn't offered by your screen. Pick one in the game's options or set it with `config`.

## Notes

- Known issue: on wider resolutions you can see some things at the edges of the screen that are normally hidden, for example in cutscenes or behind buildings into no man's land at the edges of the world. This is an accepted regression.
- As of Nov 2026 only 3440x1440 with 180Hz has been tested extensively, with unit tests for others. The game has been stable on this resolution with only cosmetic regressions as mentioned above, but YMMV on anything else. Testing and reports are welcome.

## Credits

Costume Quest was developed and published by Double Fine Productions. Its interface uses Scaleform GFx by Autodesk. This project isn't affiliated with either, and the game names and trademarks belong to their owners.

## License

The scripts, tools, tests and documentation here are under the MIT License, see `LICENSE`. It covers this project's own files, not the game.
