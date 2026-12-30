# Pace-DXR, Phase 0: research and feasibility

Branch `engine-translator`, from `main` at `0b13e44` (1.2.3), 2026-12-29. This memo ends in a go/no-go table; Venix has since approved Phase 1 for VK-PROXY: see [vulkan-present.md](vulkan-present.md).

**In short**

| Mode | Works in tests | Gain over today's Pace | Proposal |
|---|---|---|---|
| CLASSIC | yes | - | stays the default and the fallback |
| VK-PROXY (helper with Vulkan) | each part on its own, on one RX 9060 XT; not yet as one helper | not measured, none expected: the same FSR, another API | **go only with a waiver**: it cannot have XeSS frame generation, Xe Low Latency or NoExcuse, and the plan asks for every feature in every mode |
| VK-DRIVER (DXVK under the game) | only in part: Pace cannot share pictures with it as it does today, half of the object motion is lost, no culling, no Anti-Lag 2 | unknown: only Arma can tell | **hold**, until one test in Arma without Pace's upscaling shows more fps |
| DX12-ON12 | yes, complete | none: about 5 times the frame time in a draw-heavy test, no Anti-Lag 2; CLASSIC already presents with Direct3D 12 | **no-go** |

How to read this memo: PASS and FAIL were run on the PC below. "Not Arma" marks numbers of small test programs: they compare the ways with each other and say nothing about fps in the game. **UNVERIFIED** was not run; the experiment that would settle it is beside it. Nothing in this phase was run inside Arma.

Test PC: Ryzen 5 5600, RX 9060 XT 16 GB, driver 26.12.1 (Vulkan 1.4.367), Windows 11, 3440x1440 at 200 Hz.

## 1. What Pace is today, in ten points

1. **Loader** (`pace_loader.c`): Arma imports `DirectInput8Create`, so Windows loads Pace's `dinput8.dll` before any code of the game runs. It stays off when BattlEye is loaded. The real calls go to System32's DLL.
2. **Import hooks** (`pace_core.c`, `pace_window.h`): `D3D11CreateDevice`, `D3D11CreateDeviceAndSwapChain`, `CreateDXGIFactory`, `PeekMessageA` and `GetRawInputData` in the game's import table.
3. **Swapchain** (`pace_window.h`): the factory's `CreateSwapChain` is patched. The helper starts first, the game's swapchain goes onto a hidden window, and its `Present` is Pace's.
4. **Context hooks** (`pace_calls.h`): 20 functions of the context's table. They are checked again and again, because Microsoft's runtime puts some of its own back.
5. **Capture** (`pace_camera.h`, `pace_lowres.h`, `pace_motion.h`, `pace_weapon.h`, `pace_culling.h`): camera, jitter, depth, object motion and the weapon are read from the game's buffers and draws.
6. **Bridge** (`pace_bridge.c`): compute passes write scene, depth, motion and masks into shared pictures.
7. **Link** (`pace_link.h`, `pace_link_game.h`): 1 KB of shared memory, a ring of 4 frames, 7 named pictures, 4 named fences.
8. **Helper** (`helper/`): a separate Direct3D 12 process. One thread upscales, another presents and generates frames in the game's window.
9. **Pacing** (`pace_antilag.h`, `pace_reflex.h`, `helper/pace_pacing.h`): short queue, just-in-time start, even pacing, Anti-Lag 2 or Reflex at the game's `PeekMessage`.
10. **Recovery**: a check every 250 ms, 3 s without progress is a hang, up to three new helpers, then plain frames until the game restarts. A change of the picture's size turns Pace off until then.

So CLASSIC already presents with Direct3D 12, in every setting that uses the helper.

## 2. Where the plan had to be corrected

- **On12 cannot wrap the game's device.** [`D3D11On12CreateDevice`](https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-11-on-12) makes a *new* Direct3D 11 device on a Direct3D 12 one. The mode would have to replace the game's device at the create call Pace already hooks. That is what was tested.
- **`d3d11.maxFrameLatency` does not exist** in `dxvk.conf` of DXVK 3.2.1, nor does a state cache setting. The ones that matter for pacing are `dxgi.maxFrameLatency`, `dxgi.maxFrameRate`, `dxgi.syncInterval`, `dxvk.tearFree` and `dxvk.enableNvLowLatency2`.
- **"Back to CLASSIC within 5 s" cannot hold for DXVK's DLLs in the game folder (T1).** Windows binds them before Pace runs, so a way back needs the next game start. With T3 the choice is still open until the device is made; after that, it needs a restart too. The same goes for DX12-ON12. Only VK-PROXY can go back while the game runs (4.5).
- **The baseline should be 1.2.3, not 1.2.2**: it is what players have. No worktree of 1.2.2 was made.

## 3. Techniques T1 to T11

| | Technique | Verdict | Evidence |
|---|---|---|---|
| T1 | DXVK's DLLs in the game folder | **keep for the test in Arma, discard for shipping** | `arma3_x64.exe` imports `d3d11.dll` and `dxgi.dll` by bare name, neither is in Windows' KnownDLLs, and it has no `SetDefaultDllDirectories`: the pair would be picked. In the game: UNVERIFIED (4.2). No way back without a restart |
| T2 | Forwarding shim DLL | **discard** | FAIL: with a small `d3d11.dll` beside the test program that gave out an On12 device, `hooks_test` and `weapon_test` crashed, object motion was zero and culling skipped nothing. The same device put in at Pace's hook (T3) passes all of them. Likely cause, UNVERIFIED: `from_d3d11`, see section 5 |
| T3 | Catch the create call, load another Direct3D by full path | **keep** | PASS: with Windows' pair already loaded and bound, DXVK loads from a folder of its own (4.2) |
| T4 | Hooks in the COM tables | **keep** | they hold on all three. On DXVK they stay in place without being renewed |
| T5 | D3D11On12 | **works, discard** | 4.4 |
| T6 | Helper presents in the game's window, with Vulkan | **keep** | 4.5 |
| T7 | Patching the engine's call sites | **discard** | not needed: T3 catches the device |
| T8 | Own Direct3D 11 to Vulkan layer | **discard** | forbidden by the plan. [D3D9On12](https://github.com/microsoft/D3D9On12) shows why: it is a complete driver on a separate translation library |
| T9 | Tuning by `dxvk.conf` | **only with VK-DRIVER** | keys checked against the tag, effects UNVERIFIED |
| T10 | Sharing across APIs and processes | **keep** | 4.3 |
| T11 | Adapter filtering and the like | **discard** | nothing above needs it |

## 4. Experiments

### 4.1 (0.1) Baseline in Arma: UNVERIFIED

This needs the game, played by hand. The steps are in section 6. Not Arma, `bridge_test` at 1280x720 with 70 fps: 140 shown, delay 17 to 18 ms.

### 4.2 (0.2) DXVK under Pace

DXVK [3.2.1](https://github.com/doitsujin/dxvk/releases/tag/v3.2.1), its archive checked against GitHub's digest. The tests are Pace's own, unchanged, with DXVK's DLLs beside them (T1) or loaded by full path (T3, `tests/spike_device.h`). Both ways gave the same results.

| Check | Result |
|---|---|
| T3: loads while Windows' own pair is loaded and bound | PASS. DXVK's `d3d11.dll` can be bound to *Windows'* `dxgi.dll` then; its import has to be set to its own |
| `hooks_test` | 1 FAIL: the gamma curve. The rest passes, with the game's swapchain on a hidden window |
| `weapon_test` | PASS |
| `culling_test` | the pictures are right, but nothing is really skipped: `SetPredication` is a stub in DXVK. Pace's self-test notices it |
| `motion_test` | says "all the same", yet only 1.65 of 3.17 million moving pixels got their motion |
| `motion_far_test`, `motion_kinds_test` | FAIL: motion missing in a third of the frames or in all of them |
| `bridge_test` | FAIL at the start: the shared fences are not made (4.3), so **today's Pace turns itself off on DXVK** |
| Anti-Lag 2 | not possible as it is: AMD's `amdxx64.dll` is not in the process |
| Reflex | UNVERIFIED: no NVIDIA card here |
| In Arma: start, size change, Alt+Tab, HDR, fps | UNVERIFIED, steps in section 6 |

The lost motion is not explained. Pace decides exactly the same on the processor (the same counts for every reason) and the depth test is not the cause (removing it changes nothing), so it is lost in the stream output or the pass that paints it.

### 4.3 (0.3) Sharing with the helper, the decisive one

`tests/interop_test.cpp`: two processes, four picture formats at 640x360, both directions (the middle pixel of what the game wrote, every pixel of what the helper wrote), and waits queued on the graphics card before the signal exists.

| Game's Direct3D 11 | Helper | Made by the game | Made by the helper | Fences |
|---|---|---|---|---|
| Windows' own | Direct3D 12 | PASS (name, NT handle, old handle) | PASS | PASS |
| On12 | Direct3D 12 | PASS (name, NT handle, old handle) | PASS | PASS |
| Windows' own | Vulkan | PASS | PASS | PASS |
| On12 | Vulkan | PASS | PASS | PASS |
| **DXVK** | Direct3D 12 | **FAIL**: not by name, and opening the handle **hangs the helper**, NT or old kind | **FAIL**: refused, `0x80070057` | made by the game FAIL, **made by the helper PASS** |

**The planned route fails.** The ladder below it:

| Rung | Result |
|---|---|
| (i) through the processor's memory | Works. The game's half alone costs 1.0 ms for the 3440x1440 picture and 1.3 ms for scene, depth and motion at Quality, one way, and the thread waits for the graphics card. Not Arma |
| (ii) Vulkan's external memory | **Pictures get across**: one made by Direct3D 12 is opened with Vulkan calls on DXVK's own device (`IDXGIVkInteropDevice`), all four formats in both directions, the middle pixel compared. UNVERIFIED: ordering these copies by the shared fences (the test waits for the queue to be empty instead) and their cost on the graphics card at full size. The game's thread needs 0.10 ms per copy, and a frame needs several. The interface is DXVK's own, without a promise to stay |
| (iii) upscale only | does not help: without shared pictures there is nothing to upscale |
| (iv) drop VK-DRIVER, promote another mode | see section 5 |

Not tried: DXVK with a Vulkan helper over opaque handles, and keyed mutexes. Rung (ii) looked like the shorter way.

One finding for CLASSIC: a single fence signalled by both sides stalls on Windows' own Direct3D 11. Pace has one per direction, which is right and has to stay so.

### 4.4 (0.4) Direct3D 11 on 12

All of Pace's capture tests pass on it (`hooks`, `culling`, `motion`, `motion_far`, `motion_kinds`, `weapon`), and so does `bridge_test`, with the helper killed, frozen and replaced. `ResizeBuffers` works, in 5 to 6 ms.

What a frame costs, `tests/present_test.c`, 1500 draws at 3440x1440, middle values of three runs. Not Arma:

| Way | Frame | Drawing, on the game's thread |
|---|---|---|
| Windows' own Direct3D 11, its own swapchain | 0.39 to 0.43 ms | 0.07 ms |
| Windows' own Direct3D 11, a Direct3D 12 swapchain in the same process | 0.43 to 0.46 ms | 0.07 to 0.08 ms |
| DXVK | 0.62 to 0.65 ms | 0.38 to 0.39 ms |
| **On12** | **1.97 to 2.08 ms** | **1.81 to 1.92 ms** |

AMD's driver hands draws to threads of its own, which flatters its last column; the frame column is the fair one. Arma mostly waits for its render thread, so this cost lands where it hurts. AMD's Direct3D 11 driver is not in the process either: no Anti-Lag 2.

The second row answers "helper or in the process": presenting in the game's process is cheap. It would give up what the separate process brings, a helper that can crash or hang without taking Arma with it.

### 4.5 (0.5) A helper with Vulkan

`tests/vulkan_test.cpp`, with AMD's signed DLLs of [FSR SDK 2.4.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.4.0). The window belongs to another process, as in Pace.

| Check | Result |
|---|---|
| A surface on the other process' window | PASS |
| What AMD's DLLs offer this card | upscalers 4.1.2, 3.1.6, 2.3.4; frame generation 4.0.2, 3.1.6; swapchains 4.0.0, 3.1.7 |
| Upscaling, 1706x960 to 2560x1440 | PASS, FSR 4.1.2, 2.27 ms of the graphics card |
| Frame generation | **PASS**, 4.0.2: 60 frames a second made, 120 shown; 60 without it |
| Pace's pictures and fences from the game | PASS (4.3) |
| Back to Direct3D 12 while the game runs: another process takes over, after the helper has ended and after it was killed between its frames | PASS, with a new child window for each helper. Pace does that already (`child_window` in `pace_bridge.c`); in the same window Windows refuses everybody after the first (`0x80070005`) |
| How evenly the frames come, delay, video memory against today's helper | UNVERIFIED: needs a whole Vulkan helper, so Phase 2 |
| Other cards | UNVERIFIED. By AMD's documents frame generation 4 needs an RX 9000 and Windows 11, others get 3.1.6 |

**Only with Direct3D 12**, by Intel's and NoExcuse's documents: XeSS frame generation, Xe Low Latency, NoExcuse (3x to 6x). [XeSS upscaling](https://github.com/intel/xess) has a Vulkan version, not run here. AMD's Vulkan swapchain also has no waitable object for the frame delay and no PresentMon support; Pace's short queue would need its own limiter. The picture was a plain colour: this shows that it runs, not how it looks.

## 5. (0.6) Go or no-go

| Mode | For it | Against it | Risk | Proposal |
|---|---|---|---|---|
| CLASSIC | shipped and played | - | low | **stays**, default and fallback |
| VK-PROXY | each part passed on its own (sharing, upscaling, frame generation, the way back), but no single helper has yet taken the game's pictures to the screen; the game's side stays as it is | no gain measured; loses XeSS-FG, Xe Low Latency and NoExcuse; so it breaks the plan's rule that every mode has every feature; pacing, delay and video memory unknown; a second helper to keep up; one card tested | medium | **go only if the owner waives that rule** for these three; AMD 2x only, and the menu says what is missing |
| VK-DRIVER | rung (ii) gets pictures across; Vulkan could take load off the render thread, which is the one real fps chance here | object motion broken, no culling, no Anti-Lag 2, extra copies, a private interface, restart to go back. DXVK's own README warns that changed Direct3D libraries can mean a [ban in online games](https://github.com/doitsujin/dxvk#online-multi-player-games) | high | **hold** until the test in section 6; under 10 % more fps: drop it |
| DX12-ON12 | complete, all tests pass | slower where Arma is slow, no Anti-Lag 2, nothing CLASSIC does not have | low to build, high for fps | **no-go** |

None of the three can be promised to raise fps. VK-DRIVER is the only one that might.

What Phase 1 would then be: the choice CLASSIC / Vulkan present in the menu and `panel.ini`, the watchdog for it, the helper's Vulkan side behind the same link. Nothing for the installer to put into the game folder but AMD's Vulkan DLLs.

**Worth a look in today's Pace too:** `from_d3d11` in `pace_calls.h` asks for the loaded `d3d11.dll` by name. When another mod has its own `d3d11.dll` in the game folder, that can be the wrong one of two; Pace may then take Direct3D's own functions for another mod's and leave them unhooked. This is the likely reason for the crashes under T2, not proven, and nothing was changed here. VK-DRIVER would need it fixed first.

## 6. What only the owner can run

BattlEye off, not online. Same save, same spot, view distance 15 km, one minute standing still and one minute walking, each twice.

**Baseline (0.1).** Pace 1.2.3 as installed, 2x, Quality. Scenes: dense city, open fields, vegetation at a hangar. Note real fps, shown fps and delay from Pace's counter, or record with [PresentMon](https://github.com/GameTechDev/PresentMon).

**DXVK in Arma (0.2).** Steps 1 to 4 are without Pace, so that only Direct3D 11 and DXVK are compared.
1. Close Arma and rename `dinput8.dll` beside `arma3_x64.exe` to `dinput8.off`. Play the three scenes and note the fps.
2. Take `d3d11.dll` and `dxgi.dll` out of the `x64` folder of `dxvk-3.2.1.tar.gz` and put them beside `arma3_x64.exe`. Neither file is there normally; if one is, stop, since another mod owns it.
3. Start the game. `arma3_x64_d3d11.log` in the game's folder proves that DXVK runs.
4. Play the three scenes twice, since DXVK builds its shaders the first time, and note the second. Then a size change, Alt+Tab, and HDR if used.
5. Rename `dinput8.off` back and start once more, with Pace on DXVK. Expected: the game runs, and `pace.log` says that the shared fences were not made and Pace is off.
6. Delete the two DLLs and the log. That is the whole uninstall.

If step 4 is not at least 10 % faster than step 1, VK-DRIVER is dropped.

**Where Pace runs:** F11 > Dev > Renderer > *Check the renderer* writes into `pace.log` whose Direct3D the game runs on, the versions, and what reaches Direct3D 12. It changes nothing. The F11 menu only opens once the helper has started, so it is not there in the DXVK test above; DXVK's own log is the proof there.

## 7. What was added on this branch

| File | What |
|---|---|
| `pace_backend.h`, new | *Check the renderer*. It shares nothing on a foreign Direct3D 11, because that hangs (4.3). Out of reach on DXVK for now, since the F11 menu needs a running helper |
| `pace_core.c`, `pace_settings.h`, extended | one include; one row and its action |
| `build.bat`, extended | runs `backend_test` |
| `tests/backend_test.c`, new | that check, on Windows' own Direct3D 11 and on DXVK |
| `tests/interop_test.cpp`, `tests/spike_device.h`, `tests/present_test.c`, `tests/vulkan_test.cpp`, new | the experiments. Not part of `build.bat`; how to build each is at its top or below |
| everything else | untouched |

The plan asked for the experiments as switches in the Dev page. Only the harmless check is there: swapping the game's device from a menu is the feature itself, and that waits for approval.

`build.bat test` was run in full but for one stop: `link_test` with XeSS-FG once read a delay of 0.00 ms. It passed when repeated, and so did the two tests after it when run by hand, though `bridge_test` also showed 0.0 ms once. The helper, the link and the bridge are the same as on `main`, so this branch did not bring it; it is worth a look there.

<details>
<summary>Building the experiments</summary>

`VKH` is [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers)`\include`, `KIT` is `Kits\FidelityFX` of AMD's SDK. Neither is in this repository. DXVK's DLLs go into a test folder, never into Arma's for these.

```
x86_64-w64-mingw32-clang++ -municode -std=c++17 -O2 -static -I%VKH% -o interop_test.exe tests/interop_test.cpp -ldxguid -lole32
x86_64-w64-mingw32-clang -O2 -static -D_WIN32_WINNT=0x0A00 -o present_test.exe tests/present_test.c -ld3d11 -ld3d12 -ldxgi -ldxguid -ld3dcompiler_47 -luser32
x86_64-w64-mingw32-clang++ -municode -std=c++20 -O2 -static -D_WIN32_WINNT=0x0A00 -I%VKH% -I%KIT% -o vulkan_test.exe tests/vulkan_test.cpp -ld3d12 -ldxgi -ldxguid
```

Any test of Pace on another Direct3D: add `-include tests/spike_device.h` and `-DSPIKE_ON12` or `-DSPIKE_DXVK` (DXVK's DLLs in `spike\` beside the program). For `hooks_test`, add `-DSPIKE_CORE` and let `pace_install` take `spike_device`, `spike_device_and_chain` and, with DXVK, `spike_factory` in place of the functions it found.
</details>

## 8. Sources, and how far they were read

- Read for the points above: [Direct3D 11 on 12](https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-11-on-12); the documents of AMD's FSR SDK 2.4.0 on Vulkan, frame generation and its swapchain; Intel's guides for XeSS, XeSS-FG and XeLL; DXVK's `dxvk.conf`, README and the source of its device, sharing and interop interfaces.
- Only looked through: [D3D1211On12](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D1211On12), D3D9On12's README, [ReShade](https://github.com/crosire/reshade)'s swapchain wrapper, PresentMon's README.
- Not used: PIX, RenderDoc, the Direct3D 12 debug layer and Vulkan's validation layers. They belong to the work on a mode, and first of all to the lost motion on DXVK.
- Pace's own code was read for section 1, except most of the drawing code in `pace_panel.c`, and of several tests only the beginning.
