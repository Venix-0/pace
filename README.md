# Pace

**FSR and XeSS upscaling and frame generation for Arma 3, set up from an in-game menu.**

[![Release](https://img.shields.io/github/v/release/Venix-0/pace)](https://github.com/Venix-0/pace/releases/latest)
[![Licence: MIT](https://img.shields.io/badge/licence-MIT-blue)](LICENSE)

Arma 3 has neither FSR, XeSS nor frame generation of its own. Pace adds them without changing any of the game's files: it follows the game's Direct3D 11 calls, works out how everything on the screen moved, and hands each frame to a Direct3D 12 program that upscales it, adds generated frames and shows the result.

<img src="docs/menu.png" alt="The Pace menu, opened with F11" width="520">

> [!IMPORTANT]
> **This is the nightly branch**, for trying new things early. It is the [release](https://github.com/Venix-0/pace/releases/latest) plus **NVIDIA DLSS 4.5**, for upscaling and for frame generation up to 6x, on RTX 20 and later.
>
> DLSS is experimental: it has only been tested against a stand-in for NVIDIA's DLL, **never on an RTX card**, and MFG-Unlocker has never run inside Pace at all. [Reports](#test-another-graphics-card) are very welcome.
>
> RTX cards start with it if it is installed. It can be changed in the F11 menu under *Upscaler* and *Engine*. If it cannot run or crashes, XeSS or AMD's takes over, and `pfg_helper.log` says why. See [DLSS](#dlss). There is no download for this branch: [build it](#build-from-source), then run `installer\Install.bat` with the two built files next to it.

## Contents

- [Features](#features)
- [Performance](#performance)
- [Requirements](#requirements)
- [Install, update, remove](#install-update-remove)
- [Settings](#settings)
- [How it works](#how-it-works)
- [Limitations](#limitations)
- [Troubleshooting](#troubleshooting)
- [Build from source](#build-from-source)
- [Credits and licence](#credits-and-licence)

## Features

- **Upscaling** by AMD's FSR or Intel's XeSS, in five modes from Native to Ultra, changed while you play.
- **Frame generation**: AMD's or Intel's XeSS at 2x, or 3x to 6x with the optional NoExcuse-FG.
- **Motion vectors for what moves**: people, vehicles, swaying plants and the weapon in your hands, not only the camera.
- **Sharp weapon and sights**: guns, scopes and reticles are drawn again at full resolution over the upscaled picture.
- **Low latency**: a short render queue, frames started just in time, and AMD Anti-Lag 2, NVIDIA Reflex or Intel Xe Low Latency, by your card.
- **A menu for your card**: it only shows what your graphics card can run and what is installed.
- **Even pacing**: frames come at a steady beat, even when Arma's frame times jump. The helper does the waiting, so it costs no fps.
- **Sets itself up**: the first start picks the upscaler, the mode and frame generation for your graphics card and screen.
- **Performance overlay** with real fps, shown fps and latency.
- **Recovery**: if the Direct3D 12 program hangs or crashes, Pace starts a new one and the game keeps running.

## Performance

All figures are from a **multiplayer server**, read from the in-game counter while playing. They are not a controlled benchmark, and yours will differ.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/fps-dark.svg">
  <img src="docs/fps-light.svg" alt="Real fps. City: 45 to 50 without Pace, 55 to 57 with it. Open fields: 75 without Pace, 90 to 100 with it." width="760">
</picture>

| Real fps, before frame generation | Without Pace | With Pace | Gain |
|---|---|---|---|
| City | 45 to 50 | **55 to 57** | about 18 % |
| Open fields | 75 | **90 to 100** | 20 to 33 % |

With 2x frame generation about twice as many frames are shown: around 110 in the city and 180 to 200 in the open.

**Latency**, from input to picture, with 2x frame generation on: **18 to 21 ms** in the city and **13 ms** in the open. The monitor's own delay is not included. Latency without Pace was not measured.

**Test setup:** Ryzen 5 5600, Radeon RX 9060 XT 16 GB, 3440 × 1440, Quality mode, AMD 2x, **15 km view distance**.

### Over the project

| Build | City, real fps | Open fields, real fps | Latency at 2x |
|---|---|---|---|
| First builds | 24 to 28 | not noted | not noted |
| Slow memory reads removed, new helper program | 45 to 50 | 65 to 80 | 20 to 24 ms |
| 1.1, Direct3D part rewritten | **55 to 57** | **90 to 100** | **13 to 21 ms** |

The first builds were slower than the game without Pace. Latency at 6x came down by about 20 ms along the way, to 50 to 55 ms.

### What to expect

Arma 3 is mostly limited by the processor, and upscaling only takes work off the graphics card. Going from Native to Ultra therefore adds just a few real fps on the test PC. If your fps stay low, lowering the overall view distance helps more than any setting in Pace.

## Requirements

| | |
|---|---|
| System | Windows 10 or 11, 64-bit |
| Game | Arma 3, 64-bit |
| Graphics card | AMD Radeon. Only the RX 9060 XT has been tested. Pace may start on NVIDIA and Intel cards too, but nobody has checked: [reports are welcome](#test-another-graphics-card). XeSS needs Shader Model 6.4. |
| BattlEye | **Off.** Pace stays off while BattlEye runs and does nothing to get around it, so you cannot join servers that require it. |

No Arma mod is needed: there is nothing to load in the launcher, and servers do not need anything either.

## Install, update, remove

1. Download `Pace-1.2.3.zip` from [Releases](https://github.com/Venix-0/pace/releases/latest) and unpack it.
2. Close Arma 3 and run `Install.bat`. It finds the game by itself.
3. Turn BattlEye off in the Arma 3 Launcher, start the game and press **F11**.

The installer downloads the other parts straight from their makers, and checks them before it touches the game folder:

| What | From | Checked by |
|---|---|---|
| AMD FSR upscaling and frame generation (about 90 MB) | [AMD's FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) | AMD's digital signature |
| Intel XeSS upscaling and frame generation (about 101 MB, optional, it asks first; recommended for Intel cards) | [Intel's XeSS SDK](https://github.com/intel/xess) | Intel's digital signature |
| NVIDIA DLSS (276 MB, optional, it asks first, only with an RTX card) | [NVIDIA's Streamline](https://github.com/NVIDIA-RTX/Streamline) | a fixed checksum and NVIDIA's digital signature |
| MFG-Unlocker, for DLSS frame generation on RTX 20 and 30 and 3x to 6x on RTX 40 (7 MB, optional, it asks first, only with DLSS) | [dashdogy's releases](https://github.com/dashdogy/MFG-Unlocker/releases) | a fixed checksum |
| NoExcuse-FG, for 3x to 6x (optional, it asks first) | [versodv's releases](https://github.com/versodv/NoExcuse-FG/releases) | the checksum GitHub publishes |

> [!WARNING]
> NoExcuse-FG is made for single player. Its author warns against using it in games with an anti-cheat running, and so does MFG-Unlocker's. Without them, Pace has 2x.

**Update:** run the new version's `Install.bat`. Your settings stay.

**Remove:** run `Uninstall.bat`. It deletes `dinput8.dll` and the `Pace` folder, with your settings and saved pictures. If another mod's `dinput8.dll` was there before, it is put back.

<details>
<summary><b>Files in the Arma 3 folder</b></summary>

| File | What it is |
|---|---|
| `dinput8.dll` | Pace inside the game |
| `Pace\pace_helper.exe` | the Direct3D 12 program |
| `Pace\amd_fidelityfx_*.dll` | AMD's FSR and frame generation |
| `Pace\libxess.dll`, `Pace\libxess_fg.dll`, `Pace\libxell.dll` | Intel's XeSS, if it is installed |
| `Pace\sl.*.dll`, `Pace\nvngx_dlss*.dll` | NVIDIA's DLSS, if it is installed |
| `Pace\MFGUnlocker.dll`, `Pace\MFG-Unlocker\` | MFG-Unlocker with its settings and logs, if it is installed |
| `Pace\panel.ini` | Pace's settings. Delete it to go back to the defaults. |
| `Pace\rdna3_mlfg.ini` | NoExcuse-FG's settings, if it is installed |
| `Pace\report.txt` | the last [test report](#test-another-graphics-card) |
| `Pace\shots\` | pictures from *Save FSR picture* |
| `pace.log`, `pfg_helper.log` | logs of the two parts |

Pace's own code has no networking: only the installer downloads anything, and logs stay on your PC.

</details>

## Settings

Press **F11** in the game. Changes apply at once and are saved, unless the menu says that a restart is needed.

### First start

With no settings saved yet, Pace picks these by itself. Everything else starts at the defaults below, and an update keeps your settings.

| | What it picks |
|---|---|
| Mode | *Quality*. *Balanced* or *Perf* if that is too many pixels for the card, for example an RX 6600 or RTX 3060 at 3440 × 1440. |
| Upscaler | *FSR* on Radeon cards, *DLSS* on RTX cards, *XeSS* on others, if they are installed. |
| Engine | *DLSS* on RTX cards (RTX 20 and 30: with MFG-Unlocker), *XeSS* on Intel cards, if they are installed. *FSR* on others. |
| Multiplier | *2x*. *Off* on screens below 100 Hz, because 2x leaves the game half the screen's rate: 30 real fps at 60 Hz. |

Only the RX 9060 XT is measured. The other cards are placed around it by their speed class.

The menu only shows what your graphics card can run and what is installed, so yours can have fewer rows and choices than the tables here. To add XeSS, DLSS or NoExcuse-FG, run `Install.bat` again.

### Picture

| Setting | Default | What it does |
|---|---|---|
| Mode | Quality | How large Arma renders the 3D world. *Native* keeps full size and only smooths edges. The other modes render smaller, and the upscaler rebuilds the picture. |
| Upscaler | FSR | *FSR*, *XeSS* or, on RTX cards, *DLSS* (experimental). The picture holds for a second while it changes. |
| Sharpness | 66 % | Sharpens the finished picture. Too much makes leaves and wires shimmer. |
| Motion vectors | Full | *Full*: everything that moves. *Weapon*: only your gun. *Camera*: fastest, but moving things smear. |
| Auto render scale | Off | The real fps to keep. While the graphics card cannot, Arma renders smaller than the mode says. The line under it says what the limit is. See [below](#auto-render-scale). |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/pixels-dark.svg">
  <img src="docs/pixels-light.svg" alt="Pixels rendered in each mode: Native 100 %, Quality 44 %, Balanced 35 %, Perf 25 %, Ultra 11 %." width="760">
</picture>

### Frame generation

| Setting | Default | What it does |
|---|---|---|
| Multiplier | 2x | Frames shown for each real one: Off, 2x to 6x, or Auto. On a Radeon, more than 2x needs NoExcuse-FG and switches to it by itself. |
| Engine | FSR | *FSR*: AMD's, 2x, on any card. *NoExcuse*: up to 6x, on Radeon cards from the RX 6000 on. *XeSS*: 2x, on Intel's own cards up to 4x. *DLSS*: RTX cards, experimental. The picture holds for a second when it changes. |
| Even pacing | On | Shows frames at an even beat when Arma's are uneven. Costs no fps. |
| Shown fps limit | Screen | The most frames shown, and what Auto aims for. NoExcuse only. |
| Artifact guards | set by NoExcuse | Fewer halos on generated frames for a little more graphics card time. NoExcuse only. |

### Delay and limits

| Setting | Default | What it does |
|---|---|---|
| Anti-Lag 2 (AMD),<br>NVIDIA Reflex,<br>Xe Low Latency (Intel) | Off | Less input delay, by the card's own maker. Helps most when the graphics card is the limit. It is on by itself with the XeSS and DLSS engines, which bring their own. Xe Low Latency only comes with the XeSS engine. Reflex has not been tested on a real card yet. |
| Real fps limit | None | The most frames Arma itself renders. With AMD's frame generation on and no limit set, Pace uses the screen's refresh rate divided by the multiplier. |
| V-Sync | Off | No tearing, more delay. Leave it off with FreeSync. |

### Overlay and menu

| Setting | Default | What it does |
|---|---|---|
| Performance overlay | Top right | Real and shown fps, in a corner of your choice. |
| Show latency | Off | Adds the time from input to picture to the overlay, without the screen's own delay. |
| Panel size | 100 % | Size of the menu. Drag its title to move it. |

**Reset** puts these settings back to their defaults, with mode, upscaler, multiplier and engine as at the [first start](#first-start). **Test report** is explained [below](#test-another-graphics-card). **Dev** opens experimental and test settings, such as a free render scale, texture detail, object motion limits, NoExcuse's own options and culling checks. They can look wrong or cost fps.

### Test another graphics card

Pace has only run on one PC, so results from other cards help a lot, good or bad:

1. Play for a minute or more with Pace on.
2. Press **F11** and click **Test report**. Pace writes `Pace\report.txt` in the Arma 3 folder.
3. Attach that file to an [issue](https://github.com/Venix-0/pace/issues) and say what looked wrong, if anything.

If Pace cannot start or turns itself off, it writes the report by itself.

The report has the graphics card, driver, processor, memory, screen, fps, latency, Pace's settings and the last lines of its logs. Folders, your Windows user name and your PC's name are taken out. Nothing is sent anywhere: you can read the file before you share it.

## How it works

### The two parts

Arma 3 uses Direct3D 11, and AMD's current FSR and frame generation need Direct3D 12. So Pace has two parts that share pictures on the graphics card:

```mermaid
flowchart LR
    subgraph game["arma3_x64.exe, Direct3D 11"]
        A["Arma 3"] -->|"draw calls, camera"| B["dinput8.dll<br>collects picture, depth and motion"]
    end
    subgraph helper["pace_helper.exe, Direct3D 12"]
        C["Upscaling<br>FSR, XeSS or DLSS"]
        D["Frame generation<br>AMD, NoExcuse-FG,<br>XeSS or DLSS"]
    end
    B -->|"small picture, depth,<br>motion, mask"| C
    C -->|"upscaled picture"| B
    B -->|"finished frame<br>with interface"| D
    D --> E["Screen"]
```

- **`dinput8.dll`** is loaded because Arma asks for DirectInput by that name. It passes DirectInput on to Windows and follows the game's Direct3D calls.
- **`pace_helper.exe`** is started by the DLL, shows its picture in the game's window and ends with the game.

The pictures stay on the graphics card. The parts use shared textures, and shared fences tell each side when the other is done. Camera data and settings go through a small block of shared memory.

### One frame, step by step

```mermaid
sequenceDiagram
    participant A as Arma 3
    participant P as dinput8.dll
    participant H as pace_helper.exe
    participant S as Screen
    A->>P: draws the 3D world, smaller than the screen
    Note over P: shifts the camera by part of a pixel,<br>notes what moved
    A->>P: starts on the back buffer: the world is finished
    P->>H: picture, depth, motion vectors, mask
    H->>P: upscaled picture
    Note over P: sharpens it, lays the sharp<br>weapon and reticle over it
    A->>P: draws its interface at full size
    A->>P: Present
    P->>H: finished frame, with menu and overlay
    H->>S: generated frame
    H->>S: real frame
    P->>A: start the next frame, just in time
```

The interface is drawn after upscaling, so text and icons keep the screen's full resolution. Frame generation gets the picture both with and without the interface, so that it can tell the two apart.

### Upscaling

FSR and XeSS build a sharp picture from several small ones. For that they need four things from each frame:

| Input | Where Pace gets it |
|---|---|
| **Picture** | What Arma reads when it scales the finished world up to the screen. Pace takes that picture before it is scaled. |
| **Depth** | The game's depth buffer, corrected for the part of the range Arma uses for the world. |
| **Motion vectors** | Where each pixel was in the last frame. [More below](#motion-vectors). |
| **Mask** | Reticles and scope glass, where the upscaler should rely less on earlier frames. |

**Render size.** Arma has a function that its own *Sampling* option uses. Pace finds it in the running game by its code, not by a fixed address, so it can survive game updates. If it is not found, only the menu's render sizes are missing.

**Jitter.** Each frame, Pace shifts the camera by less than a pixel, so that the upscaler sees slightly different samples every time. The pattern gets longer as the picture gets smaller: 8 positions at Native, 18 at Quality and 72 at Ultra.

**Textures.** A smaller picture makes Direct3D pick blurrier textures. Pace corrects that by the render scale. It leaves out the extra sharpness AMD suggests, because in testing that made distant detail flicker about as much as with no FSR at all.

**FSR or XeSS.** In tests on the RX 9060 XT, FSR was closer to a full-size picture while the camera moved, and XeSS while it stood still. At 3440 × 1440 XeSS took 3.8 ms of graphics card time a frame, FSR 2.9 ms.

### Auto render scale

Set it to the real fps you want to keep, for example 60. When the graphics card is what holds Arma back, Pace makes the render size smaller in up to two steps, to 76 % and 56 % of the mode's pixels, and goes back when there is room again.

- **It only helps when the graphics card is the limit.** In a big city that is mostly the processor. Pace sees the difference and leaves the size alone. If a smaller size brings nothing, it is taken back.
- **Each change stops the picture for a moment**, about 25 to 100 ms on the test PC. So Pace waits some seconds before a change, and longer each time it went back up too early.
- *Ultra* is already the smallest size the upscalers take, so it has no steps. It needs *Short queue* on the Dev tabs, which is on by default.

In a test with too much work for the graphics card it went from 36 to 60 real fps. It has not been tried in Arma yet.

### Motion vectors

For anything that stands still, the camera's movement and the depth say where a pixel was. People, vehicles, plants and your weapon move by themselves, and without their own vectors they would smear.

For those, Pace runs the game's own vertex shader once more and writes the positions into a buffer instead of onto the screen. Compared with the positions kept from the last frame, that gives each thing's own motion, including bones and wind.

```mermaid
flowchart LR
    A["Arma draws<br>something"] --> B{"Moved, large enough,<br>and room left?"}
    B -->|no| Z["Camera's motion"]
    B -->|yes| E["Run its vertex<br>shader again"]
    E --> F["Position now, minus<br>position last frame"]
    F --> G["Its own motion"]
```

Things that turn out to stand still are left out for a while and checked again later. This, the size limit and a target for the number of objects keep the processor cost low.

**Precision.** Arma's maps reach coordinates of tens of thousands of metres, where its numbers are only exact to about 4 mm. That is enough to make nearby things tremble. Pace takes the camera's motion from an object that stood still between two frames, which avoids the error.

### Weapon, scopes and reticles

A thin reticle is what upscaling damages most. Pace repeats the draws of the weapon and sights into its own pictures at full resolution, then lays them over the upscaled frame.

- **Before upscaling**, reticle lines are filled in with the colours around them, so they leave no trail.
- **After upscaling**, the full-resolution lines go back on top.
- **A scope's lens** is drawn once with a white and once with a black scene behind it. The difference shows how much of the world comes through at each pixel, and so where the reticle is.

### Frame generation

Frame generation works out a frame between two real ones from their pictures, depth and motion. It makes movement look smoother, but **it does not make the game react faster**: your input only counts in real frames, and higher multipliers cost some of those.

| | AMD | NoExcuse-FG | XeSS |
|---|---|---|---|
| Multiplier | 2x | 2x to 6x, Auto | 2x |
| Installed | always | only if you agree | only if you agree |
| Best for | lowest delay, steadiest pacing | high refresh rates | an alternative to AMD at 2x |

XeSS turns on Intel's own delay reduction, Xe Low Latency, by itself. It needs the [Microsoft Visual C++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe) 14.40 or later.

[DLSS](#dlss) is on this branch only.

In a test at 3440 × 1440 with 45 real fps on the RX 9060 XT, XeSS took 27 ms from input to picture and AMD's 26 ms.

### DLSS

Experimental, on this branch only. Pace uses NVIDIA's DLSS 310.9.16 (DLSS 4.5) through Streamline 2.14.

| Graphics card | Upscaling | Frame generation | With MFG-Unlocker |
|---|---|---|---|
| RTX 50 | yes | up to 6x | not needed, not loaded |
| RTX 40 | yes | 2x | up to 6x |
| RTX 20 and RTX 30 | yes | no, AMD's 2x runs | up to 6x, on RTX 20 experimental |

- **Upscaling** needs nothing extra. NVIDIA picks the model by mode: the newest ones, made for DLSS 4.5, in *Perf* and *Ultra*, and the one before in the others. The newest cost RTX 20 and 30 cards more time than later ones.
- **Frame generation** turns on NVIDIA Reflex by itself and needs hardware-accelerated GPU scheduling in Windows. The overlay has no latency figure with it yet.
- **[MFG-Unlocker](https://github.com/dashdogy/MFG-Unlocker)** by dashdogy is a separate, unofficial program under the MIT licence. It changes NVIDIA's files in the memory of `pace_helper.exe`, never in Arma and never on the disk. Pace turns its menu off; the multiplier is the one in the F11 menu. The installer takes the version that knows Pace's DLSS files.
- **If the helper crashes with DLSS** when the game starts, or twice while you play, Pace goes on with XeSS or FSR and AMD's frame generation, and saves that. You can pick DLSS again in the menu.

### Pacing and latency

A frame that is finished early and then waits in a queue is old when you see it. Three parts of Pace shorten that wait, and a fourth keeps the beat even:

| Part | What it does |
|---|---|
| **Short queue** | Arma waits for the graphics card before it starts another frame, so frames do not pile up. |
| **Just-in-time start** | Pace measures how long finished frames wait and starts the next one that much later, so it uses newer input. |
| **Anti-Lag 2, Reflex** | AMD's or NVIDIA's driver holds the processor back right before the game reads your input. |
| **Even pacing** | Arma's frame times jump, above all in cities. The helper shows early frames a little later, at a beat just under their average. Arma works on its next frame meanwhile, so this costs no frame rate, only a little delay. Not used above about 80 real fps. |

After a slow stretch, AMD's frame generation can hold the game at the slow rate although it could be faster again. Pace sets its pacing so that it lets go: in tests between 28 and 51 real fps that gave 5 to 22 ms less delay with uneven frames, and up to 19 % more real fps. At higher frame rates the same setting made every second picture come 1 to 3 ms too soon, so it now follows the frame rate: in tests at 3440x1440 the gaps between pictures changed by 0.5 instead of 2.8 ms on average at a limit of 100 real fps, and by 1.1 instead of 2.7 ms at 78 fps, mostly with up to 1 ms more delay. This holds for AMD's engine on every card, NVIDIA too; DLSS frame generation paces its pictures itself.

The latency in the overlay runs from the moment Arma reads your input until Windows reports the real frame on the screen.

### FSR versions

AMD's DLL picks the newest version the graphics card can run. There is nothing to set.

| Graphics card | Upscaling | AMD's frame generation |
|---|---|---|
| RX 9000 series | FSR 4.1 | 4.0 |
| RX 6000 and RX 7000 series | FSR 4.1, its INT8 model | 3.1 |
| Others | FSR 3.1. [XeSS](#upscaling) is the better choice there | 3.1. On Intel cards Pace uses XeSS for both |

`pfg_helper.log` says which versions run.

### Video memory

The helper needs video memory of its own. At 3440 × 1440 with AMD's frame generation, measured on one PC:

| | *Quality*, 2x | Frame generation off when the game starts |
|---|---|---|
| RX 9000 series | 688 MB | 406 MB |
| RX 6000 and RX 7000 series | 742 MB | 406 MB |
| Older and other makers' cards, with FSR | 703 MB | 368 MB |

Only the first row was measured on such a card. For the others the RX 9060 XT was made to use the [versions](#fsr-versions) they get.

Frame generation that is off is not loaded until you turn it on. The 3.1 versions only get room for the mode in use. The picture holds for a second when you turn frame generation on for the first time, or pick a mode that needs more room.

### Culling

Off by default, in the menu under **Dev**, **Tests**. Arma is mostly limited by the processor, and this only saves work for the graphics card: in play it skipped 0 to 2 draws a frame.

Pace can skip large buildings that are completely hidden. The test is made in the same frame it is used in, so nothing is hidden because of an old result:

```mermaid
flowchart LR
    A["Large building<br>about to be drawn"] --> B["Graphics card tests its box<br>against this frame's depth"]
    B -->|"any part visible"| C["Drawn"]
    B -->|"fully covered"| D["Skipped"]
```

Anything uncertain is drawn. A building's box must measure the same three times and pass several checks before it can be skipped, and one result in 32 is still checked after that. After eight wrong results culling turns itself off. The gain is small in most places.

**Draw test**, on the same page, measures what culling could give at the very most where you stand. For about 30 seconds it holds back Arma's draws in turns, so the picture goes wrong on purpose, and it counts how many draws showed nothing. Close the menu, stand still, and read the result on that page or in `pace.log`.

On one PC (Ryzen 5 5600, RX 9060 XT) holding back every draw of the main view changed 61.4 fps to 60.5 in a town and 104.9 to 109.0 in the open, although 62 % and 50 % of the draws showed nothing. Arma's own work before the draws is the limit there.

**Profiler** shows which parts of Arma that work is in. For 25 seconds it looks about 600 times a second where Arma's busiest threads are, and changes nothing. The result is in `pace.log` and `Pace\profile.txt`.

### If something goes wrong

The DLL watches the helper four times a second. If the helper crashes, or leaves work undone for three seconds, it is replaced:

```mermaid
stateDiagram-v2
    direction LR
    [*] --> Running: game starts
    Running --> Restarting: crash or hang
    Restarting --> Running: new helper
    Restarting --> Off: failed more than 3 times
    Running --> Off: resolution changed
    Off --> [*]: game restarts
```

When Pace is off, the game's own frames go straight to its window and you can keep playing.

## Limitations

- **BattlEye** must be off.
- **Changing the resolution** while playing turns Pace off until the game restarts.
- **Exclusive full screen** is not used. The game stays in its window, even when Arma asks for full screen.
- **Tested on one PC only.** Other Radeon cards may work, but nobody has checked.
- **Generated frames** can show halos around fast-moving things.

## Troubleshooting

| Problem | Try |
|---|---|
| F11 does nothing | Check that BattlEye is off and that `dinput8.dll` is next to `arma3_x64.exe`. The end of `pace.log` says why Pace is off. |
| Pace turned off while playing | Restart the game. This happens after a change of resolution. |
| Everything near the gun is blurred | Set Depth of Field to 0 in Arma's video options. |
| Leaves and wires shimmer | Lower Sharpness, use a higher mode, or turn on FSAA in Arma. |
| Moving things smear | Set Motion vectors to Full. |
| XeSS is chosen, but FSR or AMD's frame generation runs | Install the [Microsoft Visual C++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe). `pfg_helper.log` says what is missing. |
| DLSS is chosen, but AMD's frame generation runs | Turn on hardware-accelerated GPU scheduling in Windows and update the graphics driver. RTX 20 and 30 also need [MFG-Unlocker](#dlss). `pfg_helper.log` says what is missing. |
| 3x to 6x feels slow | Go back to 2x. Higher multipliers cost real fps and add delay. |
| The modes do not change the render size | See `pace.log`: a game update may have changed the function Pace looks for. Arma's own Sampling option still works. |
| Something else | Open an [issue](https://github.com/Venix-0/pace/issues) with a [test report](#test-another-graphics-card). |

## Build from source

1. Install [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (UCRT, x86_64) and put its `bin` folder on PATH.
2. Get AMD's [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) and set `FFX` to its `Kits\FidelityFX` folder.
3. Get Intel's [XeSS SDK](https://github.com/intel/xess) 3.0 and set `XESS` to its `inc` folder. Get the headers of [Streamline](https://github.com/NVIDIA-RTX/Streamline) 2.14 and set `SL` to its `include` folder.
4. Run `build.bat`. It makes `build\dinput8.dll` and `build\pace_helper.exe`, which only work as a pair.

`build.bat test` also runs the main tests. The ones that need a graphics card use AMD's DLLs from `build\run` and are skipped if those are missing.

<details>
<summary><b>Source files</b></summary>

| File | What is in it |
|---|---|
| `pace_loader.c`, `pace_core.c` | start, log, shared state |
| `pace_window.h`, `pace_calls.h` | the game's device, window and Direct3D calls |
| `pace_camera.h` | the camera and its motion |
| `pace_motion.h` | motion vectors of moving things |
| `pace_weapon.h` | weapon, scopes and reticles |
| `pace_lowres.h`, `pace_render.c` | the picture below native size, and setting that size |
| `pace_culling.h` | culling |
| `pace_measure.h` | the draw test |
| `pace_profile.h` | the profiler |
| `pace_bridge.c` | pictures for the helper, sharpening, pacing |
| `pace_link.h`, `pace_link_game.h` | the link between the two parts, starting and replacing the helper |
| `pace_settings.h`, `pace_choices.h`, `pace_store.h`, `pace_panel.c` | settings and the F11 menu |
| `pace_antilag.h`, `pace_reflex.h` | Anti-Lag 2 and NVIDIA Reflex |
| `pace_setup.h`, `pace_report.h` | first start, test report |
| `pace_shot.h` | *Save FSR picture* |
| `helper\pace_helper.cpp` | the Direct3D 12 program |
| `helper\pace_xess.h`, `helper\pace_xefg.h` | XeSS upscaling and frame generation |
| `helper\pace_dlss.h` | DLSS upscaling and frame generation |
| `installer\` | install and uninstall scripts |
| `tests\` | tests for each part, with what they check at the top of each file |

</details>

## Credits and licence

- **Venix**: Pace.
- **AMD**: FSR, frame generation and Anti-Lag 2.
- **Intel**: XeSS and Xe Low Latency.
- **NVIDIA**: DLSS, Reflex and Streamline.
- **versodv**: [NoExcuse-FG](https://github.com/versodv/NoExcuse-FG).
- **dashdogy**: [MFG-Unlocker](https://github.com/dashdogy/MFG-Unlocker).

Neither AMD, Intel, NVIDIA, versodv nor dashdogy is involved in Pace.

Pace is under the [MIT licence](LICENSE). AMD's parts are listed in [THIRD-PARTY.md](THIRD-PARTY.md).

Not affiliated with or endorsed by Bohemia Interactive. Arma 3 is a trademark of Bohemia Interactive a.s.
