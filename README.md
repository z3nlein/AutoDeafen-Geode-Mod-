# AutoDeafen+

A Geometry Dash mod for [Geode](https://geode-sdk.org) that works like auto deafen, but for your whole PC: once you reach a percentage you choose, every program except Geometry Dash goes silent. When you die, finish the level, pause or leave, everything comes back.

## Features

- Mutes all other programs from a percentage you set, including ones that start playing later
- Deafens Discord with a hotkey instead of muting it, so viewers of your stream should keep hearing the game
- Any key, key combination or mouse button 4/5 can be the deafen key
- Exception list for programs that should never be muted
- Leaves programs alone that you muted yourself
- Restores the sound on the next start if the game crashes while everything is muted

## Requirements

- Windows
- Geometry Dash 2.2091
- Geode 6.2.0 or newer

## Installation

1. Download `autodeafenplus.geode` from the [latest release](https://github.com/z3nlein/AutoDeafen-Geode-Mod-/releases/latest). It is ready to use, you do not have to build anything.
2. Close Geometry Dash and put the file into `Geometry Dash\geode\mods`. In Steam you find the game folder with right click > Manage > Browse local files.
3. Start the game and set your percentage in the settings of AutoDeafen+.

To update, replace the file with the new one. Your settings are kept. If you still have an older file called `z3nle.automute.geode` in that folder, delete it, because it is the same mod.

### Discord setup

1. In Discord, open Settings > Keybinds and add a keybind with the action **Toggle Deafen**.
2. Set the same key as **Deafen Key** in the settings of AutoDeafen+ (default: F8).

Without this step Discord stays audible. If you do not stream, you can turn off **Discord Stream** instead. Discord is then muted like every other program.

## Settings

| Setting | Default | What it does |
|---|---|---|
| Enable AutoDeafen+ | on | Turns the mod on or off |
| Percent | 50 | Everything is muted from this percentage on |
| Unmute on Pause | on | Gives the sound back while the game is paused |
| In Practice Mode | off | Also mute in practice mode |
| With Start Position | off | Also mute in test mode |
| Mute Windows Sounds | on | Also mute the Windows system sounds |
| Discord Stream | on | Deafen Discord with the hotkey instead of muting it |
| Deafen Key | F8 | Has to match the keybind in Discord |
| Exceptions | empty | Programs that are never muted, for example `obs64.exe, Spotify.exe` |

## Good to know

- **Recording:** muting a recording program can also remove the game sound from its recordings. Add yours to **Exceptions**. HasteClip is never muted.
- **Deafen key:** the mod presses it in the middle of a level, so do not use a key that does something in the game. Controller buttons do not work.
- **Toggle Deafen is a toggle:** if you are already deafened when the mod presses the key, Discord undeafens you. For the same reason, do not let another auto deafen mod deafen Discord at the same time.
- **Key names:** Geode shows keys by their position on a US keyboard. On a German keyboard, Z is shown as "Y". The correct key is still pressed.
- **Platformer levels** have no percentage, so nothing is muted there.

## Building from source

Only needed if you want to change the code.

You need Visual Studio 2022 Build Tools (C++), CMake, Ninja, Git, the [Geode CLI](https://github.com/geode-sdk/cli) and version 6.2.0 of the Geode SDK with its binaries. `GEODE_SDK` has to point to the SDK, and `geode` has to be in your `PATH`.

Run this in an **x64 Native Tools Command Prompt for VS 2022**:

```bat
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

The finished mod is `build\z3nle.automute.geode`. The releases contain the same file under the name `autodeafenplus.geode`.

If the compiler stops with error C3615 in `Geode/utils/file.hpp`, apply the small fix from this repository to your SDK and build again:

```bat
git -C "%GEODE_SDK%" apply "%CD%\patches\geode-sdk-6.2.0-msvc.patch"
```

### Tests

The tests run without the game. They need `GEODE_SDK` and the same command prompt:

```bat
cmake -S test -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

They use real audio sessions and real key presses on your PC, but only mute small helper programs that they start themselves. Close Geometry Dash first and do not type while they run.

## License

[MIT](LICENSE)
