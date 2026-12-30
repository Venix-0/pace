# Vulkan present (Pace-DXR, Phase 1)

> **Dropped on 2026-12-29, never merged.** It worked in Arma, but it was worse than Classic and gained no fps. See *Played in Arma* below.

An experiment, off by default: `pace_helper_vk.exe` upscales, makes the frames between and shows them with Vulkan. Arma itself still draws with Direct3D 11. The other ways looked at are in [research.md](research.md).

**No fps gain was measured, and none is expected.** Everything below was measured on one PC (Ryzen 5 5600, RX 9060 XT, driver 26.12.1) with test programs. It has been played in Arma once, see below.

## Turn it on

1. Say yes to *Vulkan present* in `Install.bat` (about 73 MB more from AMD).
2. In the game: **F11**, **Dev**, **Renderer**, **Vulkan**. The first time the game stands still for about 13 s, or up to 30 s on a slower PC, while AMD's DLL builds its shaders. Let it finish. The choice is saved as `renderer=1` in `panel.ini`.

*Shown by* on that page, the line in the overlay, `pace.log` and the test report say what really runs, not what was picked.

## What it can do

| | Classic (Direct3D 12) | Vulkan |
|---|---|---|
| FSR upscaling, XeSS upscaling | yes | yes |
| AMD's frame generation, 2x | yes | yes |
| NoExcuse 3x to 6x | yes | no, it has no Vulkan version |
| XeSS frame generation, Xe Low Latency | yes | no, Intel has no Vulkan version |
| Anti-Lag 2, Reflex, motion vectors, weapon redraw, even pacing, auto render scale | yes | the same code in the game |
| Latency in the overlay | yes | not known; after a switch from Classic its last number stays (a bug, see below) |

What is missing is grey in the menu. A choice of 3x to 6x, NoExcuse or XeSS comes back with Classic.

## When it fails

Vulkan gets one try. After any failure Classic takes over, the choice is saved as Classic, and `pace.log` has the reason with the last line of `pfg_helper_vk.log`.

| Broken on purpose (`bridge_test <folder> vk`) | Noticed | Then |
|---|---|---|
| `pace_helper_vk.exe` missing | at once | Classic |
| AMD's loader or upscaler missing, or the upscaler damaged | about 0.2 s | Classic |
| The helper ends at once | at once | Classic |
| The helper starts and does nothing | 5 s | Classic |
| The upscaler damaged and Classic unable to start too (`setup_test`) | not timed | Pace off, and the next start uses Classic |
| Killed while playing | 0.2 s | Classic |
| Frozen while playing | 3.7 s | Classic |

Classic itself needs about 0.5 s to start. If the game ends within the first 300 frames with Vulkan, the next start uses Classic. That also happens when you quit that early.

**Different from the plan:** it wanted every failed start ended within 5 s. The very first start takes about 13 s here, because AMD's DLL builds its shaders, and so it is let go on as long as it works: only a helper that uses no processor time for 5 s is ended. 30 s is the limit for all.

## Measured against Classic

3440 × 1440 from 67 %, 80 real and 160 shown fps, each twice:

| | Classic | Vulkan |
|---|---|---|
| Upscaler on the graphics card | 2.9 to 3.0 ms | 3.3 to 3.4 ms |
| Scene handed over until it is upscaled | 3.2 to 3.3 ms | 3.6 ms |
| The helper's processor time per real frame | 6.5 to 6.9 ms | 5.5 to 5.7 ms |
| Video memory | 691 MB | 860 MB |

At 1280 × 720 the processor time was the other way round: 4.0 ms with Classic, 8.0 ms with Vulkan. The delay could not be compared: Vulkan does not report it, and Classic read 0.0 that day. FSR 3.1, for older cards, was about 1 dB worse in motion with Vulkan than with Direct3D 12 (30.7 against 31.8 dB), just under the test's limit of 31. FSR 4 was equal.

## Played in Arma

One session of a few minutes, 3440 × 1440 from 67 %, FSR 4.1.2, 2x, limit 100 real fps. It started in 13.3 s, stayed on, and had no failures.

| | Classic | Vulkan |
|---|---|---|
| Upscaler on the graphics card | 2.0 to 2.3 ms | 3.2 to 3.4 ms |
| Video memory of the helper | 695 MB | 903 to 913 MB |
| Time in Present | 0.5 to 1.2 ms, 3.5 while loading | 7 to 10 ms |
| Change from one handed-over frame to the next | about 1 to 3 ms | about 5 ms |

Not the same scene: Classic ran about 45 s before the switch, and the last row also uses earlier Classic sessions. A strong hint, not an exact comparison.

- **Vulkan holds the game back.** With about 6 ms of work per frame, the game got about 92 of the 100 fps allowed. The cause was not looked for; the long time in Present is the place to start.
- **Bug, not fixed:** nothing sets `latency_us` back to 0 when the Vulkan helper takes over, so the overlay and the test report go on showing Classic's last delay (32.9 ms here).

## Found in AMD's Vulkan DLLs, and worked around

All of it is inside `pace_helper_vk.exe`; AMD's files are not changed.

- **A stall for good when another program with AMD's Vulkan frame generation starts or ends.** The swapchain names its events (`PresentEvent`, `InterpolationEvent`, `PacerEvent`), so two programs wake each other's threads. The helper gives its DLL events without names. `link_test 9 vk` fails without that.
- **A hang after V-Sync changes.** Making the swapchain anew waits for the whole card, while the next frame already waits for this one. It is now done between two frames.
- **1 GB of video memory for nothing.** The upscaler and the frame generation each ask for descriptors for 8000 sets of 512 of every kind, 500 MB each. At most 10,120 of a kind are used. The helper asks for 128,000.
- **XeSS** submits to the first queue of a family, so nothing else may use that one while it is loaded.

## Tests

- All Vulkan tests pass, also with XeSS and through the whole mod (`setup_test <folder>`).
- **The generated picture itself** (`link_test 7 vk`, with a helper built with `PACE_TEST_GENERATED`) is the one from halfway between two frames: 32.8 and 33.6 dB against the right picture, 5 to 6 dB nearer to it than to either frame. Classic has 32.8 and 33.5. With the motion reversed on purpose it is 30.5 and 30.1, and the test fails.
- **`build.bat test` does not get through on this PC today.** Classic reads a delay of 0.00 ms in `link_test all` and in `link_test 2 fg=1` (XeSS frame generation), and the script stops at the first. The test and the helper from `main` read 0.0 as well, so this branch did not bring it; why Windows reports no times here is not known. With these two stops skipped, every other step passes.

## Unverified

| What | How to check it |
|---|---|
| Arma itself: picture, fps, delay, two hours without a crash | play it with both renderers in the same place; [PresentMon](https://github.com/GameTechDev/PresentMon) for the delay, since Pace does not know it here. Look at moving edges and at the HUD for the generated frames |
| Alt+Tab, moving to another screen, a minimised window, HDR | the same; a change of resolution still turns Pace off until the game restarts |
| Other cards. It needs five queues, which some Intel cards may not have; then it says so and Classic runs | `link_test all vk` on them |
| Vulkan's validation layers, RenderDoc, PIX | not run |

## Files

| File | |
|---|---|
| `helper/pace_vulkan.h`, `helper/pace_vulkan_screen.h` | new: the device, the pictures from the game, the swapchain |
| `helper/pace_helper.cpp`, `helper/pace_xess.h` | extended, behind `PACE_VULKAN`. `pace_helper.exe` is byte for byte the one from `main` |
| `pace_link_game.h`, `pace_bridge.c`, `pace_bridge.h` | extended: which helper to start, back to Classic |
| `pace_choices.h`, `pace_settings.h`, `pace_store.h`, `pace_window.h`, `pace_core.c`, `pace_panel.c`, `pace_panel.h`, `pace_report.h` | extended: the choice, the page, what is saved, the readouts |
| `installer/pace-setup.ps1`, `build.bat` | extended |
| `tests/link_test.cpp`, `bridge_test.c`, `settings_test.c`, `panel_test.c` | extended |
| `pace_link.h`, `pace_loader.c`, `helper/pace_xefg.h` and everything else | untouched |
