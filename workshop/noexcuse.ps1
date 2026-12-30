# Downloads NoExcuse-FG by versodv from its author's releases page into the Pace folder in Arma's folder. Copyright (c) 2026 Venix. MIT licence.
# Run by Pace's first start (-Yes: the player has just accepted its licence there) or by NoExcuse.bat. The game waits until it ends, 5 minutes at most.
param([string]$Game, [switch]$Yes)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # the progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$Host.UI.RawUI.WindowTitle = 'Pace - NoExcuse-FG'
$fg = 'amd_fidelityfx_framegeneration_dx12.dll'
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('pace_' + [guid]::NewGuid().ToString('N'))
try {
    if (-not $Game) {   # from !Workshop in Arma's folder, from Steam's workshop folder, or as the game's own installer wrote it down
        $places = "$PSScriptRoot\..\..", "$PSScriptRoot\..\..\..\..\common\Arma 3", (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\bohemia interactive\arma 3' -ErrorAction SilentlyContinue).main
        $Game = $places | Where-Object { $_ -and (Test-Path -LiteralPath "$_\arma3_x64.exe") } | Select-Object -First 1
        if (-not $Game) { $Game = (Read-Host 'Arma 3 was not found. Its folder').Trim('"', ' ') }
    }
    if (-not (Test-Path -LiteralPath "$Game\arma3_x64.exe")) { throw "There is no arma3_x64.exe in '$Game'." }
    if (-not $Yes) {
        Write-Host 'NoExcuse-FG by versodv adds 3x to 6x frame generation on Radeon cards from the RX 6000 on.'
        Write-Host 'It is a separate program, for personal, non-commercial use, and its author says: not in games with an anti-cheat running.'
        Write-Host 'Its licence: https://github.com/versodv/NoExcuse-FG/blob/main/LICENSE'
        if ((Read-Host 'Download it from its author and accept its licence? (y/n)') -notmatch '^y') { exit 0 }
    }
    Write-Host 'Getting NoExcuse-FG from github.com/versodv/NoExcuse-FG. Arma starts when this is done.'
    $r = Invoke-RestMethod -UseBasicParsing -TimeoutSec 30 -Uri 'https://api.github.com/repos/versodv/NoExcuse-FG/releases/latest'
    $a = @($r.assets | Where-Object { $_.name -match '^noexcuse-fg-.*-release\.zip$' })[0]
    if (-not $a) { throw 'its latest release has no such zip' }
    $null = New-Item -ItemType Directory $tmp
    Write-Host "  $($a.browser_download_url)"
    Invoke-WebRequest -UseBasicParsing -TimeoutSec 240 -Uri $a.browser_download_url -OutFile "$tmp\ne.zip"
    if ('sha256:' + (Get-FileHash -LiteralPath "$tmp\ne.zip").Hash -ne $a.digest) { throw 'the checksum is wrong' }
    Expand-Archive -LiteralPath "$tmp\ne.zip" "$tmp\ne"
    foreach ($f in $fg, 'rdna3_mlfg.ini', 'LICENSE') { if (-not (Test-Path -LiteralPath "$tmp\ne\$f")) { throw "$f is not in its zip" } }
    $core = "$PSScriptRoot\Pace\$fg"   # it needs AMD's frame generation 4.0.2 itself
    if ((Get-Item -LiteralPath $core).VersionInfo.FileVersion -notlike '4.0.2.*') { throw "it needs AMD's frame generation 4.0.2, which is not in this folder" }

    $dir = "$Game\Pace"
    $null = New-Item -ItemType Directory "$dir\licenses" -Force
    Copy-Item -LiteralPath $core "$dir\fsr402_core.dll" -Force
    Copy-Item -LiteralPath "$tmp\ne\LICENSE" "$dir\licenses\NoExcuse-FG_LICENSE.txt" -Force
    if (-not (Test-Path -LiteralPath "$dir\rdna3_mlfg.ini")) { Copy-Item -LiteralPath "$tmp\ne\rdna3_mlfg.ini" $dir }
    if (Test-Path -LiteralPath "$dir\fg_mfg_on.txt") { Copy-Item -LiteralPath "$tmp\ne\$fg" "$dir\$fg" -Force }   # it is the one in use
    Copy-Item -LiteralPath "$tmp\ne\$fg" "$dir\$fg.noexcuse" -Force   # last: with this one it counts as there
    Write-Host "NoExcuse-FG $($r.tag_name) is installed. Choose 3x or more in Pace's menu (F11) to use it." -ForegroundColor Green
    if (-not ("$((Get-CimInstance Win32_VideoController).Name)" -match 'RX 90')) {
        Write-Host 'RX 6000 and RX 7000 cards also need the setup_shaders.bat from its zip, run once.' -ForegroundColor Yellow
        if ($Yes) { Start-Sleep 8 }
    }
} catch {
    Write-Host "NoExcuse-FG was left out: $($_.Exception.Message)" -ForegroundColor Yellow
    Write-Host 'Pace works without it (2x). NoExcuse.bat in the mod''s folder tries again.'
    if ($Yes) { Start-Sleep 8 }
    exit 1
} finally { if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue } }
