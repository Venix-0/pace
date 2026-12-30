# Builds Pace from the source beside this script, on this PC, and compares it with the files that came from the Workshop.
# Copyright (c) 2026 Venix. MIT licence. Nothing is installed or changed.
# Downloaded: the compiler llvm-mingw from its author's releases, and the headers of AMD's FidelityFX SDK and Intel's XeSS SDK from
# their own repositories. Each file must have the SHA-256 written below, or nothing is run. It is all deleted afterwards.
# -Keep <folder>: also put the built files there. -Tools <folder>: only get the compiler and the headers, and leave them there.
param([string]$Keep, [string]$Tools)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # the progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$Llvm = 'llvm-mingw-20261006-ucrt-x86_64'
$LlvmFrom = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261006/$Llvm.zip"
$LlvmHash = '317492c456aa27ee607a5919f1d2d38dcdc1112516a24d0bf4b00d078f52d17a'
$Amd = 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.4.0/Kits/FidelityFX'
$Intel = 'https://raw.githubusercontent.com/intel/xess/v3.0.2/inc'
$Headers = @(
    @($Amd, 'ffx', 'api/include/dx12/ffx_api_dx12.h', 'c9afbc3c4c673723e9e5369a666f0ff54560543b5a93537f8ff453bf1c3bf530'),
    @($Amd, 'ffx', 'api/include/ffx_api.h', '4d9dcf243ef5efbf03340a02f16b51a22053243a22e8a9a0b3ce91c26982b4bf'),
    @($Amd, 'ffx', 'api/include/ffx_api_loader.h', '18d1901dbbc881e8131b91c65ad44bb3b4a1de6c31435d5b75236f16727ba80e'),
    @($Amd, 'ffx', 'api/include/ffx_api_types.h', '53f07c113a9ba493f297656e4481b6539aed0afc9f3cc8da682aa477d270c46c'),
    @($Amd, 'ffx', 'framegeneration/include/dx12/ffx_api_framegeneration_dx12.h', '8ddb1cb78f83caf3598509df4968e84c851504cd6c00d9923261a5fc2c7ef0ed'),
    @($Amd, 'ffx', 'framegeneration/include/ffx_framegeneration.h', 'bc78a18aa95f5157b4699b0602700592b624788c5bc55d1762cb46a1b6557ca1'),
    @($Amd, 'ffx', 'framegeneration/include/ffx_framegeneration_api_types.h', '396596af3df63310674e8036abd2ad0fcd061e61334e7a2c76653a2be3c686b4'),
    @($Amd, 'ffx', 'upscalers/include/ffx_upscale.h', '13091e7fe5fd9c82b1fb7c044b9f08f664d9653f599d2ea500738709236fca4d'),
    @($Intel, 'xess', 'xess/xess.h', '98dc435f5aed252d83a161fc1f86223f20c67eb863214fe3b5cb215a3f6e3319'),
    @($Intel, 'xess', 'xess/xess_d3d12.h', 'a582a60c3e39ee6fd6aa4871e23082cfb5ec510f98a19fc04acf7a7edb2f6b6c'),
    @($Intel, 'xess', 'xess_fg/xefg_swapchain.h', '39f20fc1eef0b5d3fd41e25a2c5c04734d1a2cbdcf3f3da1c86cefef181ce976'),
    @($Intel, 'xess', 'xess_fg/xefg_swapchain_d3d12.h', '1aa9a1c31214aaefb2c4ca4fd3bce29a166c8384148466d69f679ea554cf2dbc'),
    @($Intel, 'xess', 'xell/xell.h', '0a65a677001edf473156e6ed1d6cf97150fa12ff9930811bbaf4613b080c11b2'),
    @($Intel, 'xess', 'xell/xell_d3d12.h', 'e3b07f2f3adc317416a6aaa2343ae9b56c7707a34bb0e56fbefea14463a76bce'))

function Test-Hash([string]$file, [string]$hash) { (Test-Path -LiteralPath $file) -and (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -eq $hash }
function Get-Checked([string]$url, [string]$to, [string]$hash) {   # one from a run that was stopped is used again
    if (Test-Hash $to $hash) { return }
    $null = New-Item -ItemType Directory (Split-Path $to) -Force
    Invoke-WebRequest $url -OutFile $to -UseBasicParsing
    if (-not (Test-Hash $to $hash)) { Remove-Item -LiteralPath $to -Force; throw "$url is not the file it should be (wrong SHA-256). Nothing of it was run." }
}

$old = $env:PATH
try {
    $source = "$PSScriptRoot\source"
    if (-not $Tools -and -not (Test-Path -LiteralPath "$source\build.bat")) { throw "The folder 'source' is missing next to this script." }
    if (-not [Environment]::Is64BitOperatingSystem) { throw 'Pace needs 64-bit Windows.' }
    $work = if ($Tools) { $Tools } else { Join-Path $env:LOCALAPPDATA 'PaceBuild' }   # not beside this script: Steam looks after that folder
    $null = New-Item -ItemType Directory $work -Force
    if ((New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($work))).AvailableFreeSpace -lt 1.5GB) { throw "Building needs 1.5 GB free on the drive of $work. It is given back afterwards." }

    if (-not $Tools) { Write-Host 'Pace is built on this PC from the source in this folder.' }
    Write-Host "`n1. The compiler, llvm-mingw (191 MB), from github.com/mstorsjo/llvm-mingw"
    Get-Checked $LlvmFrom "$work\$Llvm.zip" $LlvmHash
    Write-Host '2. Headers of AMD''s FidelityFX SDK and Intel''s XeSS SDK, from their GitHub repositories'
    foreach ($h in $Headers) { Get-Checked "$($h[0])/$($h[2])" "$work\$($h[1])\$($h[2].Replace('/', '\'))" $h[3] }

    Write-Host '3. Unpacking the compiler'
    if (Test-Path -LiteralPath "$work\$Llvm") { Remove-Item -LiteralPath "$work\$Llvm" -Recurse -Force }
    # without the parts for other processors
    & "$env:SystemRoot\System32\tar.exe" -xf "$work\$Llvm.zip" -C $work --exclude "$Llvm/armv7-w64-mingw32" --exclude "$Llvm/aarch64-w64-mingw32" --exclude "$Llvm/i686-w64-mingw32" --exclude "$Llvm/python"
    if ($LASTEXITCODE) { throw 'The compiler could not be unpacked.' }
    if ($Tools) { exit 0 }

    Write-Host '4. Building'
    if (Test-Path -LiteralPath "$work\source") { Remove-Item -LiteralPath "$work\source" -Recurse -Force }
    Copy-Item -LiteralPath $source "$work\source" -Recurse
    Get-ChildItem -LiteralPath "$work\source" -Recurse -File | ForEach-Object { $_.IsReadOnly = $false }
    $env:PATH = "$work\$Llvm\bin;$env:SystemRoot\System32;$env:SystemRoot"
    $env:FFX = "$work\ffx"; $env:XESS = "$work\xess"; $env:CC = $env:CXX = $env:WINDRES = ''
    & "$env:SystemRoot\System32\cmd.exe" /d /c "`"$work\source\build.bat`""
    if ($LASTEXITCODE) { throw 'The build failed; the lines above say why.' }
    $env:PATH = $old

    Write-Host "`nBuilt. The same source and compiler always give the same files:"
    $wrong = 0
    foreach ($f in @('dinput8.dll', 'pace_game.dll'), @('pace_helper.exe', 'Pace\pace_helper.exe'), @('pace_x64.dll', 'pace_x64.dll')) {
        $new = (Get-FileHash -LiteralPath "$work\source\build\$($f[0])" -Algorithm SHA256).Hash
        $same = Test-Hash "$PSScriptRoot\$($f[1])" $new
        if (-not $same) { $wrong++ }
        Write-Host "  $($new.ToLower())  $($f[1])  $(if ($same) { 'the same' } else { 'DIFFERENT' })" -ForegroundColor $(if ($same) { 'Green' } else { 'Red' })
        if ($Keep) { $null = New-Item -ItemType Directory $Keep -Force; Copy-Item -LiteralPath "$work\source\build\$($f[0])" $Keep -Force }
    }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    if ($wrong) { throw "$wrong of the files here were not built from this source." }
    Write-Host "`nThe files here were built from exactly this source." -ForegroundColor Green
} catch { Write-Host "`n$($_.Exception.Message)" -ForegroundColor Red; exit 1 }
finally { $env:PATH = $old }
