# Third-party code in Pace

Pace's own code is under the MIT licence in `LICENSE`. These parts are AMD's and stay under AMD's MIT licence:

| Part | Where | Copyright |
|---|---|---|
| FidelityFX SDK headers (used to build `pace_helper.exe` and `pace_helper_vk.exe`) | not in this repository | (C) 2026 Advanced Micro Devices, Inc. |
| RCAS sharpening, from FidelityFX Super Resolution 1 | `pace_bridge.c` | (c) 2021 Advanced Micro Devices, Inc. |
| Anti-Lag 2 interface, from the Anti-Lag 2 SDK | `pace_antilag.h` | (c) 2024 Advanced Micro Devices, Inc. |

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

`pace_reflex.h` uses function numbers and a structure from NVIDIA's [NVAPI headers](https://github.com/NVIDIA/nvapi), under the same MIT licence, Copyright (c) 2019-2026, NVIDIA CORPORATION & AFFILIATES. The permission and the disclaimer above apply to it too.

`tests/interop_test.cpp` calls two interfaces of [DXVK](https://github.com/doitsujin/dxvk) by their layout and identifiers (zlib licence, Copyright (c) 2017 Philip Rebohle, 2019 Joshua Ashton, 2019 Robin Kertels, 2023 Jeffrey Ellison). DXVK itself is not in this repository or its releases.

`pace_helper.exe` and `pace_helper_vk.exe` are also built with the headers of Intel's XeSS SDK (Copyright (C) Intel Corporation), and `pace_helper_vk.exe` with Khronos' [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) (Apache License 2.0 or MIT, Copyright 2015-2026 The Khronos Group Inc.). They are not in this repository.

The installer downloads these from their owners. They are not part of Pace and are not in this repository or its releases:

- AMD's FSR files, under the [FidelityFX SDK licence](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/main/Kits/FidelityFX/docs/license.md).
- Intel XeSS, XeSS-FG and Xe Low Latency, optional, under the [Intel Simplified Software License](https://github.com/intel/xess/blob/main/LICENSE.txt).
- NoExcuse-FG by versodv, optional, under [its own licence](https://github.com/versodv/NoExcuse-FG/blob/main/LICENSE) (all rights reserved; personal, non-commercial use).
