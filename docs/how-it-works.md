# How it works

Costume Quest draws its 3D world with a vertical field of view that stays fixed, so a wider window already shows more to the sides (Hor+). What breaks on ultrawide screens is everything layered on top of the world: the menus, the HUD, speech bubbles, battle menus and the mouse.

## What goes wrong without the fix

The interface is made of Flash movies authored for a 1280x720 stage. On a window wider than 16:9 the game lets each movie fill the whole window and crops the top and bottom of the stage. That has four visible effects:

- Menus and the HUD lose their top and bottom edges and are scaled up.
- Battle menus and speech bubbles drift away from the character they belong to, because the game converts a character's screen position into stage units as if the stage were exactly as wide as the window.
- Some screens, such as the battle card, already centre a 16:9 frame, and their markers land toward the middle of the screen instead of on the character.
- The game decides what the player can see (used for things like characters walking back onto their path out of sight) with a camera fixed to 16:9, so the extra width at the sides counts as off screen.

## What the fix changes

Every change is a small rewrite of the executable, checked against the expected original bytes before anything is written.

| change | effect |
| --- | --- |
| UI frame | On windows wider than 16:9 each Flash movie gets a centred 16:9 viewport, the same picture you see on a 16:9 screen. The game's own copy of the viewport is restored right after, so nothing persists into the next frame. |
| UI renderer | Lets the renderer accept a viewport narrower than the window instead of falling back to the full window. |
| Mouse | Shifts the mouse position into that centred frame before Flash sees it, so clicks and hover land where the menu is drawn. |
| Speech bubbles and markers | Converts screen positions into the centred frame with the real width of the window, so they stay on the character. |
| Battle menus | The same conversion for battle actors and the action menu. |
| Visibility | The game's visibility camera and its inverse use the real window aspect once it is wider than 16:9. |
| Battle frame | While the game shows its battle border, the areas beside the centred frame are cleared to black, as the border sits on a black matte at 16:9. Battle cutscenes still use the full width. |
| Menu bars | While an in-game menu is open, the areas beside the centred frame take that menu's own backdrop: dimmed for the notebook and stamp shop, opaque for the costume chooser and the sell screen, none for the pause screens. They stay black while no game is running. |
| Controllers | Joystick and controller events from the main event loop reach the game, each controller gets one device, and a controller connected later is added once. |
| SDL2 (Linux) | The executable's library path entry becomes a lower priority search path, so the current SDL2 from Steam's runtime is used instead of the 2013 development snapshot in the game folder. That is what makes controllers work. The game's other libraries are still found in its folder. |
| Saved display mode | The game looks up the saved resolution and refresh rate exactly. A rate saved through the old SDL2 can be 1 Hz below what current SDL2 lists, such as 179 against 180, so the lookup now falls back to the same resolution within 1 Hz when there is no exact match. |

On a 16:9 or narrower window every changed routine takes the original path and produces the original result. The library path, the display mode lookup, the controller changes and the frame rate apply at every size. The new code lives in unused parts of the executable, which the build tool checks for size.

## The Windows build

The Windows executable gets the same changes, rewritten for its own code. The new code sits in a section added at the end of the file, with relocation entries for every address it uses, so Windows can still load the game at a random address. The battle and menu side bars are drawn with Direct3D 9 calls instead of the renderer's own, inside a state block that puts every device setting back afterwards. The Linux-only library path, display mode and SDL2 controller changes are not needed, as the Windows build reads controllers through XInput and lists display modes through Direct3D.

The stamp shop's backdrop is darker on Windows and dims the screen edges almost to black, so its bars follow that. The refresh rate comes from the display mode the game applied, or the desktop mode in a window.

## Frame rate

The game advances its logic in fixed 30 Hz ticks and only draws when a tick has run. The patch sets the tick length to the refresh period of the game's display mode, from 30 to 240 Hz, so it draws once per refresh. At 30 Hz every value is the original one.

Code that assumes 30 ticks per second is kept on wall-clock time:

- Tick-count timeouts in pathing, navigation and falling are scaled by the rate.
- The physics substep and the locomotion step follow the tick length.
- The minimum step a character takes is scaled to the tick, so slow walkers still reach their mark.
- Player trigger volumes are sampled at 30 Hz, so a knockback volume fires once.
- A short stair step that a step bevel pushes back is climbed smoothly across ticks.

## Freezes when an area's weather changes

Each area of the town has its own weather and lighting, and crossing into a new one starts that area's fog and drifting particle effects. So that an effect looks settled from its first frame, the game runs it ahead for a warm-up time set per effect before showing it, and the frame waits until that is done.

The warm-up is most likely meant to be capped at 90 seconds but because the code has the wrong symbol for this, its in reverse. A reversed comparison makes 90 seconds the minimum instead, so an effect authored for say 20 seconds is always forced to run for 90. This causes hitches like large fog effects in the countryside costing up to 130 ms in one frame. The game had this freeze at 30 fps too but at higher refresh rates it is more noticeable.

The fix reverses that comparison in the particle and the ribbon variants which is most likely what the originally intention was, so each effect uses its own warm-up time up to 90 seconds. The fog effects live about 13 seconds, so 20 seconds still shows them settled, and the freeze drops to about 20 ms at the same crossing.

## Building the patch

`patches/<target>/patch.s` holds the new code, `sites` lists where it goes with the expected original bytes, and `tools/build_patch.py` assembles it with GNU as and ld, checks every site and cave size, and writes `changes.tsv` and the checksums in `manifest`. The installers only read `manifest` and `changes.tsv`.
