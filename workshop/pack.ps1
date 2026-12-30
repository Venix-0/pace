# Makes the Workshop folder build\workshop\@Pace, for Arma 3 Tools' Publisher. Copyright (c) 2026 Venix. MIT licence.
# Needs what build.bat needs. AMD's and Intel's files are downloaded once into build\vendor and must have the SHA-256 written here.
# What is on the disk is what is packed. It fails if a program is in it that is not in the list below.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path $PSScriptRoot
$to = "$root\build\workshop\@Pace"
$amd = 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.4.0/Kits/FidelityFX'
$intel = 'https://raw.githubusercontent.com/intel/xess/v3.0.2'
$vendor = @(
    @("$amd/signedbin/amd_fidelityfx_loader_dx12.dll", 'Pace\amd_fidelityfx_loader_dx12.dll', 'e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb'),
    @("$amd/signedbin/amd_fidelityfx_upscaler_dx12.dll", 'Pace\amd_fidelityfx_upscaler_dx12.dll', 'aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace'),
    @("$amd/signedbin/amd_fidelityfx_framegeneration_dx12.dll", 'Pace\amd_fidelityfx_framegeneration_dx12.dll', 'e6843252f58b0341a0d80f6a20bc0d840643ee95bc48c22cac08745344577bb6'),
    @("$amd/docs/license.md", 'licenses\AMD_FSR_SDK_license.md', '32357259b965d6a8001e9e508ba60eda6034027c5923a7d226ffbaff813c2bfb'),
    @("$intel/bin/libxess.dll", 'Pace\libxess.dll', '251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7'),
    @("$intel/bin/libxess_fg.dll", 'Pace\libxess_fg.dll', 'ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27'),
    @("$intel/bin/libxell.dll", 'Pace\libxell.dll', 'd2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7'),
    @("$intel/LICENSE.txt", 'licenses\Intel_XeSS_LICENSE.txt', '784be42c39a4a4d03cf85d88e15e59d75828fca773ce45b8dbfffbd7eaf208df'),
    @("$intel/third-party-programs.txt", 'licenses\Intel_XeSS_third-party-programs.txt', 'e8d8899dbfc4de0e8ca25560be9358e03c1405d7c956d20a1838c3c709b9b51c'))
$own = @(@('pace_x64.dll', 'pace_x64.dll'), @('dinput8.dll', 'pace_game.dll'), @('pace_helper.exe', 'Pace\pace_helper.exe'))   # build\ -> the item

& "$env:SystemRoot\System32\cmd.exe" /d /c "`"$root\build.bat`""
if ($LASTEXITCODE) { throw 'the build failed' }
if (Test-Path -LiteralPath $to) { Remove-Item -LiteralPath $to -Recurse -Force }
$null = New-Item -ItemType Directory "$to\addons", "$to\source", "$to\Pace", "$to\licenses", "$root\build\vendor" -Force
foreach ($v in $vendor) {
    $have = "$root\build\vendor\$(Split-Path $v[1] -Leaf)"
    if (-not (Test-Path -LiteralPath $have)) { Invoke-WebRequest $v[0] -OutFile $have -UseBasicParsing }
    if ((Get-FileHash -LiteralPath $have -Algorithm SHA256).Hash -ne $v[2]) { Remove-Item -LiteralPath $have; throw "$($v[0]) is not the file it should be" }
    Copy-Item -LiteralPath $have "$to\$($v[1])"
}
foreach ($f in $own) { Copy-Item -LiteralPath "$root\build\$($f[0])" "$to\$($f[1])" }

# what auto_publish.py on the server has to get too: commit it with the change it belongs to
[IO.File]::WriteAllText("$PSScriptRoot\hashes.txt", ((@($own | ForEach-Object { "$((Get-FileHash -LiteralPath "$to\$($_[1])" -Algorithm SHA256).Hash.ToLower())  $($_[1].Replace('\', '/'))" }) -join "`n") + "`n"))

# the source, without pictures and tests: what git knows and what is new and not ignored
$files = & git -C $root ls-files --cached --others --exclude-standard
if ($LASTEXITCODE) { throw 'git ls-files failed' }
foreach ($f in $files | Where-Object { $_ -notmatch '^(docs|tests)/|^\.|auto_publish' -and (Test-Path -LiteralPath "$root\$_") }) {
    $null = New-Item -ItemType Directory (Split-Path "$to\source\$f") -Force
    Copy-Item -LiteralPath "$root\$f" "$to\source\$f"
}
Remove-Item "$to\source\installer\*.bat"   # they are for the zip on GitHub
foreach ($f in 'Check.bat', 'Uninstall.bat', 'NoExcuse.bat', 'noexcuse.ps1', 'pace-build.ps1', 'README.txt', 'mod.cpp') { Copy-Item -LiteralPath "$PSScriptRoot\$f" $to }
foreach ($f in 'LICENSE', 'THIRD-PARTY.md') { Copy-Item -LiteralPath "$root\$f" "$to\licenses\Pace_$f" }
foreach ($f in Get-ChildItem -LiteralPath $to -Recurse -File | Where-Object { $_.FullName -notlike "$to\licenses\*" -and ($_.Extension -in '.bat', '.ps1', '.txt' -or $_.Name -eq 'LICENSE') }) {   # Windows' line ends, whatever git gave
    [IO.File]::WriteAllText($f.FullName, ([IO.File]::ReadAllText($f.FullName) -replace "`r?`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
}

# the addon: a PBO is a list of names and sizes, then the files, a zero and the SHA-1 of it all
$names = [string[]]@(Get-ChildItem -LiteralPath "$PSScriptRoot\addon" -Recurse -File | ForEach-Object { $_.FullName.Substring("$PSScriptRoot\addon\".Length) })
[Array]::Sort($names, [StringComparer]::Ordinal)
$in = $names | ForEach-Object { , @($_, [IO.File]::ReadAllBytes("$PSScriptRoot\addon\$_")) }
$m = New-Object IO.MemoryStream; $w = New-Object IO.BinaryWriter $m
function Name([string]$s) { $w.Write([Text.Encoding]::ASCII.GetBytes($s)); $w.Write([byte]0) }
Name ''; $w.Write([Text.Encoding]::ASCII.GetBytes('sreV')); $w.Write((New-Object byte[] 16)); Name 'prefix'; Name 'pace_workshop'; $w.Write([byte]0)
foreach ($f in $in) { Name $f[0]; foreach ($n in 0, 0, 0, 0, $f[1].Length) { $w.Write([uint32]$n) } }
$w.Write((New-Object byte[] 21))
foreach ($f in $in) { $w.Write([byte[]]$f[1]) }
$sum = [Security.Cryptography.SHA1]::Create().ComputeHash($m.ToArray())
$w.Write([byte]0); $w.Write($sum)
[IO.File]::WriteAllBytes("$to\addons\pace_workshop.pbo", $m.ToArray())

$known = @($own | ForEach-Object { "$to\$($_[1])" }) + @($vendor | Where-Object { $_[1] -like '*.dll' } | ForEach-Object { "$to\$($_[1])" })
$all = Get-ChildItem -LiteralPath $to -Recurse -File
$programs = @($all | Where-Object { $s = [IO.File]::OpenRead($_.FullName); $a = $s.ReadByte(); $b = $s.ReadByte(); $s.Close(); $a -eq 0x4D -and $b -eq 0x5A } | ForEach-Object FullName)
if (Compare-Object $known $programs) { throw "the programs in it are not the ones expected: $($programs -join ', ')" }
foreach ($f in $own) { "$((Get-FileHash -LiteralPath "$to\$($f[1])" -Algorithm SHA256).Hash.ToLower())  $($f[1])" }
"$to`: $($all.Count) files, $([math]::Round(($all | Measure-Object Length -Sum).Sum / 1MB)) MB, $($programs.Count) programs"
