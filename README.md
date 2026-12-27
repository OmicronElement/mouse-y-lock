# Shadows of the Empire — mouse Y-lock

A local `dinput.dll` proxy for the Steam version of *Star Wars: Shadows of the Empire*.

The game reads the mouse through DirectInput like a joystick. This DLL sits next to `Shadows.exe`, forwards to Windows' real DirectInput, and can freeze the mouse **Y** axis so moving the mouse vertically does not move the character. Horizontal movement is unchanged.

It also exposes the leftover N64 debug-menu cheats through an overlay.

This is a personal overlay for a copy you own. It does **not** patch anything under `C:\Windows`.

## Install

Steam install expected at:

`C:\Program Files (x86)\Steam\steamapps\common\Star Wars Shadows of the Empire`

1. From this folder, run `install_sote_dinput.bat`.
2. Launch the game from Steam as usual (`Shadows.exe` lives in the `Sdata` folder).

If the copy into Program Files fails, run the installer as Administrator. If Steam verifies files and removes the proxy, run the installer again.

## Controls

Use these while the game window is focused:

| Key | Action |
| --- | --- |
| **F8** | Toggle mouse Y lock (starts **off**, so menus still work) |
| **Left Shift** | While held, Y passes through without turning the lock off |
| **F9** | Open the cheat overlay during a level |
| **Up / Down** | Move the cheat highlight |
| **F10** | Run the selected cheat |
| **Esc** | Close the overlay |

A short beep confirms each toggle. Status is written to `Sdata\dinput_ylock.log`.

## Cheat menu

F9 opens a console-style **GAME SECRETS** list during a playable level. Confirming a row does not implement the effect in this DLL. The proxy pokes the game's leftover N64 debug-menu state (open flag, item index, jump button) so `Shadows.exe` runs its own handlers.

Available items:

- Get all stuff
- Invincibility
- Debug display
- 50 lives
- Villains sleepy
- Kill Dash
- Teleport
- Next / restart / previous level
- Wall ghost
- Show or close the game's own debug list

The pause-screen blurbs about holding camera or crouch are challenge-point rewards, not this menu.

## Uninstall

Run `restore_sote_dinput.bat`, or delete `Sdata\dinput.dll` and restore `Sdata\dinput.dll.stock` if that backup exists.

## Build

Rebuild after changing `dinput_ylock.c`:

```bat
build_dinput.bat
install_sote_dinput.bat
```

The build script expects [TinyCC](https://bellard.org/tcc/) at `tools\tcc\tcc\tcc.exe`, then `fix_exports.py` to rename the stdcall exports (`DirectInputCreateA`, and so on). Python 3 is required for that step.

Optional self-test (no game): `out\test_ylock.exe`.

## Layout

| File | Role |
| --- | --- |
| `dinput_ylock.c` | Proxy: Y-lock, overlay, debug-menu hook |
| `dinput_ylock.def` | DLL exports |
| `fix_exports.py` | Fix TinyCC stdcall export names |
| `install_sote_dinput.bat` | Copy `out\dinput.dll` into `Sdata` |
| `restore_sote_dinput.bat` | Remove the proxy |
| `test_ylock.c` | Y-lock unit test |
