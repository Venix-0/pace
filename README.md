# Pace

**FSR 4 upscaling and frame generation for Arma 3, with an in-game menu.**

[Download](https://github.com/Venix-0/pace/releases/latest) · [Install](#install) · [Performance](#performance) · [Build](#build-from-source)

Arma 3 has neither FSR nor frame generation of its own. Pace adds both, with motion data taken from the game's own drawing, and is set up from one menu (F11) while you play.

<img src="docs/menu.png" alt="The Pace menu" width="520">

## Features

- **FSR 4 upscaling**: Native, Quality, Balanced, Performance and Ultra, with motion vectors for people, vehicles, plants and the weapon in your hands.
- **Frame generation**: AMD's at 2x, or 3x to 6x with the optional NoExcuse-FG.
- **Sharp weapon and sights**: the gun, scopes and reticles are drawn again at full resolution over the upscaled picture.
- **Low latency**: AMD Anti-Lag 2, a short render queue and even frame pacing.
- **Overlay** with real fps, shown fps and latency.

## Performance

All figures are from a **multiplayer server**, read from the in-game counter while playing. They are not a controlled benchmark, and yours will differ.

| Real fps, before frame generation | Without Pace | With Pace | Gain |
|---|---|---|---|
| City | 45 to 50 | **55 to 57** | about 18 % |
| Open fields | 75 | **90 to 100** | 20 to 33 % |

With 2x frame generation the number of frames shown is about twice that: around 110 in the city and 180 to 200 in the open.

**Latency**, from input to picture, with 2x frame generation on: **18 to 21 ms** in the city and **13 ms** in the open. The monitor's own delay is not included. Latency without Pace was not measured.

### Over the project

| Build | City, real fps | Open fields, real fps | Latency at 2x |
|---|---|---|---|
| First builds | 24 to 28 | not noted | not noted |
| Slow memory reads removed, new helper program | 45 to 50 | 65 to 80 | 20 to 24 ms |
| 1.1, Direct3D part rewritten | **55 to 57** | **90 to 100** | **13 to 21 ms** |

The first builds were slower than the game without Pace. Along the way, latency at 6x came down by about 20 ms, to 50 to 55 ms.

Test PC: Ryzen 5 5600, Radeon RX 9060 XT 16 GB, 3440x1440. Current figures use Quality mode with AMD 2x.

Arma 3 is mostly limited by the processor. If your fps stay low, lowering the overall view distance helps more than any setting in Pace.

## Requirements

- Windows 10 or 11, 64-bit, and Arma 3 (64-bit).
- An AMD Radeon card. Only the RX 9060 XT has been tested. NVIDIA cards are not supported.
- **BattlEye turned off.** Pace does not work with BattlEye and does nothing to get around it, so you cannot join servers that require it.

No Arma mod is needed: there is nothing to load in the launcher, and servers do not need anything either.

## Install

1. Download `Pace-1.1.0.zip` from [Releases](https://github.com/Venix-0/pace/releases/latest) and unpack it.
2. Close Arma 3 and run `Install.bat`. It finds the game by itself.
3. Turn BattlEye off in the Arma 3 Launcher, start the game and press **F11**.

The installer downloads the latest files straight from their makers:

| What | From | Checked by |
|---|---|---|
| AMD FSR upscaling and frame generation | [AMD's FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) | AMD's digital signature |
| NoExcuse-FG, for 3x to 6x (optional, it asks first) | [versodv's releases](https://github.com/versodv/NoExcuse-FG/releases) | the checksum GitHub publishes |

NoExcuse-FG is made for single player. Its author warns against using it in games with an anti-cheat running. Without it, Pace has 2x.

**Update:** run the new version's `Install.bat`. Your settings stay.
**Remove:** run `Uninstall.bat`. It deletes `dinput8.dll` and the `Pace` folder. If another mod's `dinput8.dll` was there before, it is put back.

## Troubleshooting

| Problem | Try |
|---|---|
| F11 does nothing | Check that BattlEye is off and that `dinput8.dll` is next to `arma3_x64.exe`. |
| Everything near the gun is blurred | Set Depth of Field to 0 in Arma's video options. |
| 3x to 6x feels slow | Go back to 2x. Higher multipliers cost real fps and add delay. |
| Something else | Open an [issue](https://github.com/Venix-0/pace/issues) with `pace.log` and `pfg_helper.log` from the game folder. Look through them first: they can contain folder names from your PC. |

## Build from source

1. Install [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (UCRT, x86_64) and put its `bin` folder on PATH.
2. Get AMD's [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) and set `FFX` to its `Kits\FidelityFX` folder.
3. Run `build.bat`. It makes `build\dinput8.dll` and `build\pace_helper.exe`, which only work as a pair. `build.bat test` also runs the main tests.

`dinput8.dll` sits in the game and collects the picture, depth and motion. `pace_helper.exe` runs FSR and frame generation in Direct3D 12 and shows the result.

## Credits

- **Venix**: Pace.
- **AMD**: FSR, frame generation and Anti-Lag 2.
- **versodv**: [NoExcuse-FG](https://github.com/versodv/NoExcuse-FG).

Neither AMD nor versodv is involved in Pace.

## Licence

Pace is under the [MIT licence](LICENSE). AMD's parts are listed in [THIRD-PARTY.md](THIRD-PARTY.md).

Not affiliated with or endorsed by Bohemia Interactive. Arma 3 is a trademark of Bohemia Interactive a.s.
