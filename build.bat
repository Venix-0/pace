@echo off
rem Builds dinput8.dll and pace_helper.exe (and with "build.bat test" also runs the tests). The two must be installed together.
rem Needs llvm-mingw 20261006 (UCRT, x86_64 host), its bin folder on PATH, and AMD's FidelityFX SDK
rem headers (folder with api, upscalers, framegeneration) in ..\sdks\ffx or in %FFX%; Intel's XeSS 3
rem headers (folder with xess) in ..\sdks\xess\inc or in %XESS%. See README.md.
rem With Khronos' Vulkan headers (folder with vulkan) in ..\sdks\vulkan\include or in %VULKAN% also pace_helper_vk.exe.
setlocal
cd /d "%~dp0"
if "%CC%"=="" set "CC=x86_64-w64-mingw32-clang"
if "%CXX%"=="" set "CXX=x86_64-w64-mingw32-clang++"
if "%FFX%"=="" set "FFX=..\sdks\ffx"
if "%XESS%"=="" set "XESS=..\sdks\xess\inc"
if "%VULKAN%"=="" set "VULKAN=..\sdks\vulkan\include"
if "%WINDRES%"=="" set "WINDRES=x86_64-w64-mingw32-windres"
if not exist build mkdir build

rem pace.rc: the version resource (Properties > Details)
"%WINDRES%" -O coff -o build/pace_res.o pace.rc || exit /b 1
rem --no-insert-timestamp keeps the build reproducible: the same compiler gives the same file; not stripped (see pace.rc)
"%CC%" -O2 -Wall -Wextra -shared -static -Wl,--no-insert-timestamp -o build/dinput8.dll pace_loader.c pace_core.c pace_bridge.c pace_panel.c pace_render.c build/pace_res.o -ldxguid pace.def -lgdi32 || exit /b 1
"%CXX%" -std=c++17 -O2 -Wall -Wextra -static -s -mwindows -Wl,--no-insert-timestamp -isystem "%FFX%" -isystem "%XESS%" -o build/pace_helper.exe helper/pace_helper.cpp -ld3d12 -ldxgi -ldxguid -lversion -lshell32 || exit /b 1
echo built build\dinput8.dll and build\pace_helper.exe
if not exist "%VULKAN%\vulkan\vulkan.h" (echo pace_helper_vk.exe skipped: no Vulkan headers in %VULKAN% & goto built)
"%CXX%" -std=c++17 -O2 -Wall -Wextra -static -s -mwindows -Wl,--no-insert-timestamp -DPACE_VULKAN -isystem "%FFX%" -isystem "%XESS%" -isystem "%VULKAN%" -o build/pace_helper_vk.exe helper/pace_helper.cpp -ld3d12 -ldxgi -ldxguid -lversion -lshell32 || exit /b 1
echo built build\pace_helper_vk.exe
:built

if /i not "%~1"=="test" exit /b 0
rem the hooks run on Direct3D 11 in software, the test plays the game and the helper
"%CC%" -O2 -Wall -static -o build/hooks_test.exe tests/hooks_test.c pace_bridge.c pace_panel.c pace_render.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\hooks_test.exe || (echo hooks_test FAILED & exit /b 1)
"%CC%" -O2 -Wall -Wextra -static -o build/render_test.exe tests/render_test.c || exit /b 1
build\render_test.exe || (echo render_test FAILED & exit /b 1)
"%CC%" -O2 -Wall -static -o build/settings_test.exe tests/settings_test.c pace_bridge.c pace_panel.c pace_render.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\settings_test.exe || (echo settings_test FAILED & exit /b 1)
"%CC%" -O2 -Wall -static -o build/setup_test.exe tests/setup_test.c pace_bridge.c pace_panel.c pace_render.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\setup_test.exe || (echo setup_test FAILED & exit /b 1)
"%CC%" -O2 -Wall -static -o build/backend_test.exe tests/backend_test.c pace_bridge.c pace_panel.c pace_render.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\backend_test.exe || (echo backend_test FAILED & exit /b 1)
rem both ends of the link, with AMD's DLLs: put them and pace_helper.exe into build\run first
if not exist build\run\amd_fidelityfx_loader_dx12.dll (echo link tests skipped: no AMD DLLs in build\run & exit /b 0)
copy /y build\pace_helper.exe build\run\ >nul || exit /b 1
"%CXX%" -std=c++17 -O2 -Wall -Wextra -static -o build/run/link_test.exe tests/link_test.cpp -ld3d11 -ldxgi -ldxguid -ld3dcompiler_47 -lgdi32 -luser32 || exit /b 1
build\run\link_test.exe all || (echo link_test FAILED & exit /b 1)
if exist build\run\libxess.dll (build\run\link_test.exe 1 up=1 || (echo link_test with XeSS FAILED & exit /b 1))
if exist build\run\libxess_fg.dll (for %%s in (2 4 5) do build\run\link_test.exe %%s fg=1 || (echo link_test with XeSS-FG FAILED & exit /b 1))
set "VK="
if exist build\pace_helper_vk.exe if exist build\run\amd_fidelityfx_loader_vk.dll set "VK=1"
if not defined VK echo Vulkan link tests skipped: no pace_helper_vk.exe or no Vulkan DLLs of AMD's in build\run
if defined VK copy /y build\pace_helper_vk.exe build\run\ >nul || exit /b 1
if defined VK (build\run\link_test.exe all vk || (echo link_test with Vulkan FAILED & exit /b 1))
if defined VK if exist build\run\libxess.dll (build\run\link_test.exe 1 vk up=1 || (echo link_test with XeSS on Vulkan FAILED & exit /b 1))
"%CC%" -municode -O2 -Wall -static -o build/bridge_test.exe tests/bridge_test.c pace_bridge.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\bridge_test.exe build\run || (echo bridge_test FAILED & exit /b 1)
if defined VK (build\bridge_test.exe build\run vk || (echo bridge_test with Vulkan FAILED & exit /b 1))
"%CC%" -municode -O2 -Wall -static -o build/memory_test.exe tests/memory_test.c -ld3d11 -ldxgi -ldxguid -lgdi32 || exit /b 1
build\memory_test.exe build\run || (echo memory_test FAILED & exit /b 1)
build\setup_test.exe build\run >nul || (echo setup_test with the real helpers FAILED & exit /b 1)
echo all tests passed
