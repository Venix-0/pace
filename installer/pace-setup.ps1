# Installs or removes Pace for Arma 3. Copyright (c) 2026 Venix. MIT licence.
# AMD's FSR files come from AMD's own GitHub repository, NoExcuse-FG (optional) from its author's releases page,
# XeSS and DLSS (optional, DLSS experimental) from Intel's and NVIDIA's, MFG-Unlocker (optional) from its author's releases page.
param([string]$Game, [switch]$Uninstall, [ValidateSet('ask', 'yes', 'no')][string]$NoExcuse = 'ask',
      [ValidateSet('ask', 'yes', 'no')][string]$XeSS = 'ask', [ValidateSet('ask', 'yes', 'no')][string]$DLSS = 'ask',
      [ValidateSet('ask', 'yes', 'no')][string]$MfgUnlocker = 'ask')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # the progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$Amd = 'GPUOpen-LibrariesAndSDKs/FidelityFX-SDK'; $AmdTested = 'v2.4.0'
$Fg = 'amd_fidelityfx_framegeneration_dx12.dll'
$XessFrom = 'https://raw.githubusercontent.com/intel/xess/v3.0.2'
$SlZip = 'https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip'
$SlHash = '32041E51DB0CAB709A271B72A352281B690C2ABBD669A827809401A5DD23956B'
# it knows certain versions of NVIDIA's files: change the two together
$MuTag = 'v1.8.2'; $MuFrom = 'https://github.com/dashdogy/MFG-Unlocker'
$MuHash = 'B8CD74E4AED75478E0A93E81E66C26FCB3E4EE22EA4533E3D95DF4B2F16C1A35'
$XessFiles = 'libxess.dll', 'libxess_fg.dll', 'libxell.dll'
$SlFiles = 'sl.interposer.dll', 'sl.common.dll', 'sl.dlss.dll', 'nvngx_dlss.dll', 'sl.dlss_g.dll', 'nvngx_dlssg.dll', 'sl.reflex.dll', 'sl.pcl.dll'

function Find-Arma {
    $places = @()
    foreach ($k in 'HKLM:\SOFTWARE\WOW6432Node\bohemia interactive\arma 3', 'HKLM:\SOFTWARE\bohemia interactive\arma 3') { $places += (Get-ItemProperty $k -ErrorAction SilentlyContinue).main }
    $steam = (Get-ItemProperty 'HKCU:\SOFTWARE\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steam) {
        $places += "$steam\steamapps\common\Arma 3"
        $list = "$steam\steamapps\libraryfolders.vdf"
        if (Test-Path -LiteralPath $list) { foreach ($m in [regex]::Matches((Get-Content -LiteralPath $list -Raw), '"path"\s+"([^"]+)"')) { $places += $m.Groups[1].Value.Replace('\\', '\') + '\steamapps\common\Arma 3' } }
    }
    foreach ($p in $places) { if ($p -and (Test-Path -LiteralPath "$p\arma3_x64.exe")) { return $p } }
    Write-Host 'Arma 3 was not found. In Steam: right-click Arma 3, Manage, Browse local files, and copy that folder''s path.'
    return (Read-Host 'Arma 3 folder').Trim('"', ' ')
}
function Test-Pace([string]$file) { (Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).VersionInfo.ProductName -eq 'Pace' }
function Get-File([string]$url, [string]$to) { Write-Host "  $url"; Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $to }
function Get-Latest([string]$repo) { Invoke-RestMethod -UseBasicParsing -Uri "https://api.github.com/repos/$repo/releases/latest" }
function Test-Signer([string]$file, [string]$who) {
    $s = Get-AuthenticodeSignature -LiteralPath $file
    if ($s.Status -ne 'Valid' -or $s.SignerCertificate.Subject -notmatch "O=`"?$who") { throw "$(Split-Path $file -Leaf) is not signed by $who" }
}
function Get-Amd([string]$tag, [string]$to) {   # only files that AMD signed are taken
    $from = "https://raw.githubusercontent.com/$Amd/$tag/Kits/FidelityFX"
    foreach ($f in 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', $Fg) {
        Get-File "$from/signedbin/$f" "$to\$f"
        $s = Get-AuthenticodeSignature -LiteralPath "$to\$f"
        if ($s.Status -ne 'Valid' -or $s.SignerCertificate.Subject -notmatch 'O="?Advanced Micro Devices') { throw "$f is not signed by AMD" }
    }
    Get-File "$from/docs/license.md" "$to\AMD_FSR_SDK_license.md"
}

try {
    if (-not $Game) { $Game = Find-Arma }
    $Game = $Game.TrimEnd('\')
    if (-not (Test-Path -LiteralPath "$Game\arma3_x64.exe")) { throw "There is no arma3_x64.exe in '$Game'." }
    Write-Host "Arma 3: $Game"
    if (Get-Process arma3_x64, pace_helper -ErrorAction SilentlyContinue | Where-Object { -not $_.Path -or $_.Path -like "$([WildcardPattern]::Escape($Game))\*" }) { throw 'Close Arma 3 first, then run this again.' }
    try { [IO.File]::WriteAllText("$Game\pace_write_test.tmp", ''); [IO.File]::Delete("$Game\pace_write_test.tmp") }
    catch { throw 'Windows does not let you write to that folder. Right-click the .bat file and choose "Run as administrator".' }
    $dll = "$Game\dinput8.dll"; $dir = "$Game\Pace"; $other = "$Game\dinput8.dll.before_pace"

    if ($Uninstall) {
        if (-not (Test-Pace $dll) -and -not (Test-Path -LiteralPath "$dir\pace_helper.exe")) { throw 'Pace is not installed there.' }
        if ((Read-Host "Remove Pace, with its settings and saved pictures in '$dir'? (y/n)") -notmatch '^y') { throw 'Stopped.' }
        if (Test-Pace $dll) { Remove-Item -LiteralPath $dll -Force }
        if (Test-Path -LiteralPath "$dir\pace_helper.exe") { Remove-Item -LiteralPath $dir -Recurse -Force }
        if ((Test-Path -LiteralPath $other) -and -not (Test-Path -LiteralPath $dll)) { Move-Item -LiteralPath $other $dll; Write-Host 'The dinput8.dll from before Pace is back.' }
        Write-Host 'Pace is removed.' -ForegroundColor Green
        exit 0
    }

    foreach ($f in 'dinput8.dll', 'pace_helper.exe') { if (-not (Test-Path -LiteralPath "$PSScriptRoot\$f")) { throw "$f is missing next to this script. Unpack the whole zip first." } }
    # everything is fetched and checked before the game folder is touched
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ('pace_' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory "$tmp\amd", "$tmp\ne"
    try {
        Write-Host "`nAMD FSR (about 90 MB), from AMD:"
        $tag = $AmdTested
        try { $tag = (Get-Latest $Amd).tag_name; Get-Amd $tag "$tmp\amd" }
        catch { Write-Host "  $tag did not work ($($_.Exception.Message)); taking the tested $AmdTested"; $tag = $AmdTested; Get-Amd $tag "$tmp\amd" }

        if ($NoExcuse -eq 'ask') {
            Write-Host "`nNoExcuse-FG by versodv adds 3x to 6x frame generation. Pace works without it (2x)."
            Write-Host 'It is a separate program, for personal, non-commercial use, and its author says: not in games with an anti-cheat running.'
            Write-Host 'Its licence: https://github.com/versodv/NoExcuse-FG/blob/main/LICENSE'
            $NoExcuse = if ((Read-Host 'Download it from its author and accept its licence? (y/n)') -match '^y') { 'yes' } else { 'no' }
        }
        $ne = $false
        if ($NoExcuse -eq 'yes') {
            try {
                $r = Get-Latest 'versodv/NoExcuse-FG'
                $a = @($r.assets | Where-Object { $_.name -match '^noexcuse-fg-.*-release\.zip$' })[0]
                if (-not $a) { throw 'its latest release has no such zip' }
                Get-File $a.browser_download_url "$tmp\ne.zip"
                if ('sha256:' + (Get-FileHash -LiteralPath "$tmp\ne.zip").Hash -ne $a.digest) { throw 'the checksum is wrong' }
                Expand-Archive -LiteralPath "$tmp\ne.zip" "$tmp\ne"
                foreach ($f in $Fg, 'rdna3_mlfg.ini', 'LICENSE') { if (-not (Test-Path -LiteralPath "$tmp\ne\$f")) { throw "$f is not in its zip" } }
                # it needs AMD's frame generation 4.0.2 itself
                $core = "$tmp\amd\$Fg"
                if ((Get-Item -LiteralPath $core).VersionInfo.FileVersion -notlike '4.0.2.*') { $null = New-Item -ItemType Directory "$tmp\core"; Get-Amd $AmdTested "$tmp\core"; $core = "$tmp\core\$Fg" }
                $ne = $true
            } catch { Write-Host "  NoExcuse-FG was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
        }

        # more upscaling and frame generation: Pace works without them
        $more = @()
        if ($XeSS -eq 'ask') {
            $cards = "$((Get-CimInstance Win32_VideoController).Name)"
            $intel = $cards -match 'Intel' -and $cards -notmatch 'NVIDIA|Radeon'   # not the processor's own next to another card
            if ($intel) { Write-Host "`nIntel XeSS (about 101 MB) is what Pace uses on your Intel graphics card, for upscaling and 2x frame generation. Recommended." }
            else { Write-Host "`nIntel XeSS (about 101 MB) is another upscaler and another 2x frame generation, for any recent graphics card. Pace works without it." }
            Write-Host 'Its licence: https://github.com/intel/xess/blob/main/LICENSE.txt'
            $XeSS = if ((Read-Host 'Download it from Intel and accept its licence? (y/n)') -match '^y') { 'yes' } else { 'no' }
        }
        if ($XeSS -eq 'yes') {
            try {
                $null = New-Item -ItemType Directory "$tmp\xess"
                foreach ($f in $XessFiles) { Get-File "$XessFrom/bin/$f" "$tmp\xess\$f"; Test-Signer "$tmp\xess\$f" 'Intel Corporation' }
                Get-File "$XessFrom/LICENSE.txt" "$tmp\xess\Intel_XeSS_LICENSE.txt"
                $more += 'xess'
            } catch { Write-Host "  XeSS was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
        }
        $rtx = @((Get-CimInstance Win32_VideoController).Name) -match 'NVIDIA.*RTX'
        if ($DLSS -eq 'ask') {
            $DLSS = 'no'
            if ($rtx) {
                Write-Host "`nNVIDIA DLSS is what Pace uses on your RTX card if you install it. Experimental: Pace's DLSS has never been tried on a real RTX card yet. The download is 276 MB, 70 MB stay."
                Write-Host 'Its licence: https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt'
                if ((Read-Host 'Download it from NVIDIA and accept its licence? (y/n)') -match '^y') { $DLSS = 'yes' }
            }
        }
        if ($DLSS -eq 'yes') {
            try {
                $null = New-Item -ItemType Directory "$tmp\dlss"
                Get-File $SlZip "$tmp\sl.zip"
                if ((Get-FileHash -LiteralPath "$tmp\sl.zip").Hash -ne $SlHash) { throw 'the checksum is wrong' }
                Add-Type -AssemblyName System.IO.Compression.FileSystem
                $z = [IO.Compression.ZipFile]::OpenRead("$tmp\sl.zip")
                try {
                    foreach ($f in $SlFiles) { [IO.Compression.ZipFileExtensions]::ExtractToFile($z.GetEntry("bin/x64/$f"), "$tmp\dlss\$f") }
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($z.GetEntry('bin/x64/nvngx_dlss.license.txt'), "$tmp\dlss\NVIDIA_DLSS_LICENSE.txt")
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($z.GetEntry('bin/x64/reflex.license.txt'), "$tmp\dlss\NVIDIA_Reflex_LICENSE.txt")
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($z.GetEntry('license.txt'), "$tmp\dlss\NVIDIA_Streamline_LICENSE.txt")
                } finally { $z.Dispose() }
                foreach ($f in $SlFiles) { Test-Signer "$tmp\dlss\$f" 'NVIDIA Corporation' }
                $more += 'dlss'
            } catch { Write-Host "  DLSS was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
        }
        # DLSS frame generation on RTX 20 and 30, more than 2x on RTX 40; RTX 50 needs no help
        if ($more -notcontains 'dlss') { $MfgUnlocker = 'no' }
        if ($MfgUnlocker -eq 'ask') {
            $MfgUnlocker = 'no'
            if ($rtx -notmatch 'GeForce RTX 50') {
                Write-Host "`nMFG-Unlocker by dashdogy (7 MB) adds DLSS frame generation to RTX 20 and RTX 30 cards, and 3x to 6x to RTX 40. Recommended for them."
                Write-Host 'It is a separate program, not from NVIDIA, that changes NVIDIA''s files in memory. Its author says: not in games with an anti-cheat.'
                Write-Host "Its licence: $MuFrom/blob/$MuTag/LICENSE"
                if ((Read-Host 'Download it from its author and accept its licence? (y/n)') -match '^y') { $MfgUnlocker = 'yes' }
            }
        }
        if ($MfgUnlocker -eq 'yes') {
            try {
                $null = New-Item -ItemType Directory "$tmp\mfg", "$tmp\mfgzip"
                Get-File "$MuFrom/releases/download/$MuTag/MFGUnlocker-$MuTag.zip" "$tmp\mfg.zip"
                if ((Get-FileHash -LiteralPath "$tmp\mfg.zip").Hash -ne $MuHash) { throw 'the checksum is wrong' }
                Expand-Archive -LiteralPath "$tmp\mfg.zip" "$tmp\mfgzip"
                foreach ($f in 'LICENSE', 'NOTICE.md') { Get-File "$MuFrom/raw/$MuTag/$f" "$tmp\mfg\MFG-Unlocker_$($f -replace '\.md$').txt" }
                Copy-Item -LiteralPath "$tmp\mfgzip\MFGUnlocker.dll" "$tmp\mfg"
                $more += 'mfg'
            } catch { Write-Host "  MFG-Unlocker was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
        }

        if ((Test-Path -LiteralPath $dll) -and -not (Test-Pace $dll)) { Move-Item -LiteralPath $dll $other -Force; Write-Host "`nAnother mod's dinput8.dll is kept as dinput8.dll.before_pace." }
        $null = New-Item -ItemType Directory "$dir\licenses" -Force
        foreach ($f in 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll') { Copy-Item -LiteralPath "$tmp\amd\$f" $dir -Force }
        Copy-Item -LiteralPath "$tmp\amd\$Fg" "$dir\$Fg.amd-original" -Force
        Copy-Item -LiteralPath "$tmp\amd\AMD_FSR_SDK_license.md" "$dir\licenses" -Force
        foreach ($f in 'LICENSE', 'THIRD-PARTY.md') { if (Test-Path -LiteralPath "$PSScriptRoot\$f") { Copy-Item -LiteralPath "$PSScriptRoot\$f" "$dir\licenses\Pace_$f" -Force } }
        if ($ne) {
            Copy-Item -LiteralPath "$tmp\ne\$Fg" "$dir\$Fg.noexcuse" -Force
            Copy-Item -LiteralPath $core "$dir\fsr402_core.dll" -Force
            Copy-Item -LiteralPath "$tmp\ne\LICENSE" "$dir\licenses\NoExcuse-FG_LICENSE.txt" -Force
            if (-not (Test-Path -LiteralPath "$dir\rdna3_mlfg.ini")) { Copy-Item -LiteralPath "$tmp\ne\rdna3_mlfg.ini" $dir }
        }
        foreach ($m in $more) {
            Copy-Item "$tmp\$m\*.dll" $dir -Force
            Copy-Item "$tmp\$m\*.txt" "$dir\licenses" -Force
        }
        # the engine chosen in the menu stays: fg_mfg_on.txt is Pace's mark for NoExcuse
        $engine = if ((Test-Path -LiteralPath "$dir\fg_mfg_on.txt") -and (Test-Path -LiteralPath "$dir\$Fg.noexcuse")) { 'noexcuse' } else { 'amd-original' }
        Copy-Item -LiteralPath "$dir\$Fg.$engine" "$dir\$Fg" -Force
        Copy-Item -LiteralPath "$PSScriptRoot\pace_helper.exe" $dir -Force
        Copy-Item -LiteralPath "$PSScriptRoot\dinput8.dll" $dll -Force
    } finally { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
    Write-Host "`nPace is installed: AMD FSR $tag$(if ($ne) { ", NoExcuse-FG $($r.tag_name)" })$(if ($more -contains 'xess') { ', XeSS' })$(if ($more -contains 'dlss') { ', DLSS' })$(if ($more -contains 'mfg') { ", MFG-Unlocker $MuTag" })." -ForegroundColor Green
    Write-Host 'Turn BattlEye off in the Arma 3 Launcher, start the game and press F11.'
    if ($ne -and -not ((Get-CimInstance Win32_VideoController).Name -match 'RX 90')) { Write-Host 'On RX 6000 and RX 7000 cards NoExcuse-FG also needs its own setup_shaders.bat, from its zip, run once.' }
} catch { Write-Host "`n$($_.Exception.Message)" -ForegroundColor Red; exit 1 }
