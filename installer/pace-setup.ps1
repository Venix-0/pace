# Installs or removes Pace for Arma 3. Copyright (c) 2026 Venix. MIT licence.
# AMD's FSR files come from AMD's own GitHub repository, NoExcuse-FG (optional) from its author's releases page,
# XeSS (optional) from Intel's. Vulkan present (optional) needs three more of AMD's.
param([string]$Game, [switch]$Uninstall, [ValidateSet('ask', 'yes', 'no')][string]$NoExcuse = 'ask',
      [ValidateSet('ask', 'yes', 'no')][string]$XeSS = 'ask', [ValidateSet('ask', 'yes', 'no')][string]$Vulkan = 'ask')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # the progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$Amd = 'GPUOpen-LibrariesAndSDKs/FidelityFX-SDK'; $AmdTested = 'v2.4.0'
$Fg = 'amd_fidelityfx_framegeneration_dx12.dll'
$AmdDx = 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', $Fg
$AmdVk = 'amd_fidelityfx_loader_vk.dll', 'amd_fidelityfx_upscaler_vk.dll', 'amd_fidelityfx_framegeneration_vk.dll'
$XessFrom = 'https://raw.githubusercontent.com/intel/xess/v3.0.2'
$XessFiles = 'libxess.dll', 'libxess_fg.dll', 'libxell.dll'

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
function Get-Amd([string]$tag, [string]$to, [string[]]$files = $AmdDx) {   # only files that AMD signed are taken
    $from = "https://raw.githubusercontent.com/$Amd/$tag/Kits/FidelityFX"
    foreach ($f in $files) {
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
    if (Get-Process arma3_x64, pace_helper, pace_helper_vk -ErrorAction SilentlyContinue | Where-Object { -not $_.Path -or $_.Path -like "$([WildcardPattern]::Escape($Game))\*" }) { throw 'Close Arma 3 first, then run this again.' }
    try { [IO.File]::WriteAllText("$Game\pace_write_test.tmp", ''); [IO.File]::Delete("$Game\pace_write_test.tmp") }
    catch { throw 'Windows does not let you write to that folder. Right-click the .bat file and choose "Run as administrator".' }
    $dll = "$Game\dinput8.dll"; $dir = "$Game\Pace"; $other = "$Game\dinput8.dll.before_pace"

    if ($Uninstall) {
        if (-not (Test-Pace $dll) -and -not (Test-Path -LiteralPath "$dir\pace_helper.exe")) { throw 'Pace is not installed there.' }
        if ((Read-Host "Remove Pace, with its settings and saved pictures in '$dir'? (y/n)") -notmatch '^y') { throw 'Stopped.' }
        if (Test-Pace $dll) { Remove-Item -LiteralPath $dll -Force }
        if (Test-Path -LiteralPath "$dir\pace_helper.exe") { Remove-Item -LiteralPath $dir -Recurse -Force }
        foreach ($f in 'pace.log', 'pfg_helper.log', 'pfg_helper_vk.log') { if (Test-Path -LiteralPath "$Game\$f") { Remove-Item -LiteralPath "$Game\$f" -Force } }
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

        if ($XeSS -eq 'ask') {
            $cards = "$((Get-CimInstance Win32_VideoController).Name)"
            $intel = $cards -match 'Intel' -and $cards -notmatch 'NVIDIA|Radeon'   # not the processor's own next to another card
            if ($intel) { Write-Host "`nIntel XeSS (about 101 MB) is what Pace uses on your Intel graphics card, for upscaling and 2x frame generation. Recommended." }
            else { Write-Host "`nIntel XeSS (about 101 MB) is another upscaler and another 2x frame generation, for any recent graphics card. Pace works without it." }
            Write-Host 'Its licence: https://github.com/intel/xess/blob/main/LICENSE.txt'
            $XeSS = if ((Read-Host 'Download it from Intel and accept its licence? (y/n)') -match '^y') { 'yes' } else { 'no' }
        }
        $xe = $false
        if ($XeSS -eq 'yes') {
            try {
                $null = New-Item -ItemType Directory "$tmp\xess"
                foreach ($f in $XessFiles) { Get-File "$XessFrom/bin/$f" "$tmp\xess\$f"; Test-Signer "$tmp\xess\$f" 'Intel Corporation' }
                Get-File "$XessFrom/LICENSE.txt" "$tmp\xess\Intel_XeSS_LICENSE.txt"
                $xe = $true
            } catch { Write-Host "  XeSS was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
        }

        $hasVk = Test-Path -LiteralPath "$PSScriptRoot\pace_helper_vk.exe"
        if ($hasVk -and $Vulkan -eq 'ask') {
            Write-Host "`nVulkan present (about 73 MB more from AMD) is an experiment: it shows the picture with Vulkan instead of Direct3D 12."
            Write-Host 'No more fps are expected of it. It stays off until you pick it in the F11 menu (Dev, Renderer).'
            $Vulkan = if ((Read-Host 'Add it? (y/n)') -match '^y') { 'yes' } else { 'no' }
        }
        $vk = $false
        if ($hasVk -and $Vulkan -eq 'yes') {
            try { $null = New-Item -ItemType Directory "$tmp\vk"; Get-Amd $tag "$tmp\vk" $AmdVk; $vk = $true }
            catch { Write-Host "  Vulkan present was left out: $($_.Exception.Message)" -ForegroundColor Yellow }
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
        if ($xe) {
            Copy-Item "$tmp\xess\*.dll" $dir -Force
            Copy-Item "$tmp\xess\*.txt" "$dir\licenses" -Force
        }
        # an older Vulkan helper must not meet this version's dinput8.dll
        foreach ($f in @('pace_helper_vk.exe') + $AmdVk) { if (Test-Path -LiteralPath "$dir\$f") { Remove-Item -LiteralPath "$dir\$f" -Force } }
        if ($vk) {
            Copy-Item "$tmp\vk\*.dll" $dir -Force
            Copy-Item -LiteralPath "$PSScriptRoot\pace_helper_vk.exe" $dir -Force
        }
        # the engine chosen in the menu stays: fg_mfg_on.txt is Pace's mark for NoExcuse
        $engine = if ((Test-Path -LiteralPath "$dir\fg_mfg_on.txt") -and (Test-Path -LiteralPath "$dir\$Fg.noexcuse")) { 'noexcuse' } else { 'amd-original' }
        Copy-Item -LiteralPath "$dir\$Fg.$engine" "$dir\$Fg" -Force
        Copy-Item -LiteralPath "$PSScriptRoot\pace_helper.exe" $dir -Force
        Copy-Item -LiteralPath "$PSScriptRoot\dinput8.dll" $dll -Force
    } finally { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
    Write-Host "`nPace is installed: AMD FSR $tag$(if ($ne) { ", NoExcuse-FG $($r.tag_name)" })$(if ($xe) { ', XeSS' })$(if ($vk) { ', Vulkan present' })." -ForegroundColor Green
    Write-Host 'Turn BattlEye off in the Arma 3 Launcher, start the game and press F11.'
    if ($ne -and -not ((Get-CimInstance Win32_VideoController).Name -match 'RX 90')) { Write-Host 'On RX 6000 and RX 7000 cards NoExcuse-FG also needs its own setup_shaders.bat, from its zip, run once.' }
} catch { Write-Host "`n$($_.Exception.Message)" -ForegroundColor Red; exit 1 }
