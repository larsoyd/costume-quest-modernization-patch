# <p align="center">Costume Quest Uncap Framerate & Ultrawide Fix</p>

<p align="center"><b>A Patch Set for Double Fine's Costume Quest (2011) for Linux & Windows on Steam</b></p>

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

The Costume Quest Modernization Patch or the Costume Quest Ultrawide Fix is a binary patch for [Costume Quest](https://www.pcgamingwiki.com/wiki/Costume_Quest) on Steam. It supports both **Linux** and **Windows** and aims to make as few changes necessary to make the game play properly on modern systems. The macOS version is not supported. 

The primary goal of the patch is to make the game run correctly and smoothly on modern screens. The patch achieves this by fixing the broken HUD on screens wider than 16:9, such as 2560x1080, 3440x1440 and 5120x1440 with added tweaks of various elements so that the game works as expected on ultrawides. This includes extending the dimming behind the inventory screen, resizing the border around the battle screen and much morse. The patch also fixes the game's hard limit on 30 fps so it can run at your screen's high refresh rate with uncapped framerates.

Aside from the main features, there has also been various bug fixes. While most relate to the removal of the FPS limit, there is also a fix for controllers on Linux and a fix for one bug that has probably existed in the game since release. There appears to be a particle loading bug that cause hitches when loading  new area with new lighting and weather effects. This bug may be behind many of the mysterious hitches occurring throughout the game. The patch reduces the lag of these areas by 81%. Read more about how it and everything else works here: [docs/how-it-works.md](docs/how-it-works.md), and how the patch is tested in [docs/testing.md](docs/testing.md).

---

This is an unofficial fix. It ships no game code or assets. The installer only changes the game executable you already have from Steam and keeps a backup of the original. It can be undone with the uninstaller or by verifying the game files in Steam.

**NB:** The GOG release and any other release on PC have not been tested and are **not officially supported**. If you wish to try them their executables must be manually located, but any changes to their binaries will make the installer error out. This patch requires that the binary is consistent with where it makes its changes, so brute forcing it would likely not work. I have no plans to port this patch to any unsupported release.


---

## Requirements

- Costume Quest from Steam (app 115100, build 81338), either the native **Linux** version or the **Windows** version. The Windows version can also run on Linux through Proton.
- A 64-bit Linux desktop or 64-bit Windows.

The fix only works with these executables, which the installer checks:

| file | checksum |
| --- | --- |
| original `Cq.bin.x86` sha256 | `8a2067b258523b6496c4b8af8d99e82e6fb5fc097b56321f4274f5405e8c1a33` |
| patched `Cq.bin.x86` sha256 | `c836cac77418673e8aa65ceb059579d079d0fa53b12e60052a590ac01e3d7078` |
| original `Cq.exe` sha256 | `d9e1ee3e7e78ae80b85f51b941b4d27beb7a205312507452cc8718aeb2bb46cf` |
| patched `Cq.exe` sha256 | `569e082e4bb3ac0e265796052b038bb3613fb3a610b4893b7eb82c0740f37754` |

If the installer refuses your copy, verify the game files in Steam and try again. A game patched by an earlier release is updated in place from the backup.

## Install

The installers are on the [releases page](https://github.com/larsoyd/costume-quest-modernization-patch/releases). The game must not be running.

It asks for two things:

- The game folder. It fills this in when the game is in the default Steam library, otherwise use Browse.
- The resolution and refresh rate. They are filled in from your main screen. Leave the size empty to keep the game's own settings. The game has to have been started once so it has saved its settings.

It puts a small config tool for changing the resolution and refresh rate outside of the game and an uninstaller in your system directory (see below for path) and then:

1. Checks the checksum of `Cq.bin.x86`, or `Cq.exe`. It stops if the file is a version it doesn't know.
2. Copies the original to `Cq.bin.x86.cqmod-original` (or `Cq.exe.cqmod-original`) and checks the copy.
3. Builds the patched file next to the game, checks its checksum and moves it into place.
4. Writes the resolution and refresh rate to the game's settings and keeps the previous ones as a backup.

---

#### Windows

Download `CostumeQuest-ModernizationPatch-1.2.0.exe` from the [releases page](https://github.com/larsoyd/costume-quest-modernization-patch/releases) and run it. It asks the two questions and then patches `Cq.exe`. It puts the tool and its uninstaller in `%LOCALAPPDATA%\Programs\costume-quest-modernization-patch`.

For a terminal, `CostumeQuest-ModernizationPatch-windows.zip` has the same tool:

```bat
cq-modernize.exe install
```

It finds Steam through the registry and its library folders. **NB:** One thing I noticed in my test is that you need to connect your controller before you start the game, unlike Linux the Windows version only looks for controllers when it starts.

---

#### Linux

Download `CostumeQuest-ModernizationPatch-1.2.0.run` from the [releases page](https://github.com/larsoyd/costume-quest-modernization-patch/releases). A downloaded file is never marked as a program, so mark it in your file manager (Properties > Permissions) or run:

```sh
chmod +x CostumeQuest-ModernizationPatch-1.2.0.run
./CostumeQuest-ModernizationPatch-1.2.0.run
```

The release also has `CostumeQuest-ModernizationPatch-linux.tar.gz` with the same tool for a terminal:

```sh
tar xf CostumeQuest-ModernizationPatch-linux.tar.gz
cd CostumeQuest-ModernizationPatch
./cq-modernize install
```

It finds the game in your Steam libraries, including extra library folders and Flatpak Steam. Add `--game-dir` with the game folder if it finds more than one copy or none.

## Resolution and refresh rate

The native Linux version keeps its display settings in `~/.local/share/doublefine/costumequest/options.sav`, the Windows version in `%APPDATA%\Doublefine\CostumeQuest\options.sav`, or under Proton in the game's prefix in `steamapps/compatdata/115100`. The config command finds the right one for the game it finds, and shows or changes the settings without starting the game:

```sh
./cq-modernize config
./cq-modernize config --resolution 3440x1440 --refresh 144 --vsync on
./cq-modernize config --restore
```

Use a refresh rate your screen offers at that resolution, as the game lists it. It also sets how often the game updates. The first change keeps a copy of your previous settings, and `--restore` puts it back.

## Uninstall

Run `~/.local/share/costume-quest-modernization-patch/uninstall-modernization-patch`, or on Windows `uninstall-modernization-patch.exe` in `%LOCALAPPDATA%\Programs\costume-quest-modernization-patch`, and choose to remove everything. With the command line tool, run `./cq-modernize uninstall`, and `./cq-modernize config --restore` if you changed the settings with it.

Either way the original executable and your previous settings come back. If the backup is gone, Steam can restore the original with Properties > Installed Files > Verify integrity of game files.

## Without the tool

The same patch exists on Linux for the Linux version of the game as a shell script, with nothing to install:

#### Linux

```sh
git clone https://github.com/larsoyd/costume-quest-modernization-patch
cd costume-quest-modernization-patch
./install.sh
./uninstall.sh
```

`install.sh` takes `--game-dir` like the tool.

## Troubleshooting

- `refused: unknown executable`: the game is a different build, or something else has changed it. Verify the game files in Steam and try again.
- `refused: no supported game found`: add `--game-dir` with the folder that contains `Cq.bin.x86` or `Cq.exe`.
- `refused: cannot write ..., close the game first`: the game is still running, or the file is read-only. Quit the game and try again.
- `refused: backup ... is not the original`: there is already a different file called `Cq.bin.x86.cqmod-original` or `Cq.exe.cqmod-original`. Move it somewhere else and run the installer again.
- The game starts at 1280x720: the saved resolution or refresh rate isn't offered by your screen. Pick one in the game's options or set it with `config`.

## Notes

- Known issue: on wider resolutions you can see some things at the edges of the screen that are normally hidden, for example in cutscenes or behind buildings into no man's land at the edges of the world. This is an accepted regression.
- As of Nov 2026 only 3440x1440 with 180Hz on Linux has been tested extensively, with a single boot test on Windows and unit tests for others. I have played the game to completion with this patch set on Linux and only cosmetic regressions as mentioned above exists, everything else works with zero regressions on an unlocked framerate. YMMV on anything else, though, so testing and reports are welcome.

## Credits

Costume Quest was developed and published by Double Fine Productions. Its interface uses Scaleform GFx by Autodesk. This project isn't affiliated with either, and the game names and trademarks belong to their owners.

## License

The scripts, tools, tests and documentation here are under the MIT License, see `LICENSE`. It covers this project's own files, not the game.
