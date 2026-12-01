param([switch]$RelayOnly, [string]$WindowsFolder, [string]$District, [string]$OutputDirectory, [switch]$Performance, [switch]$ShotTiming, [string]$HostCharacter, [switch]$VisualNoText)
$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
if (!$WindowsFolder) { $WindowsFolder = Join-Path $root 'Build/Dev/Windows' }
$exe = Join-Path (Resolve-Path -LiteralPath $WindowsFolder).Path 'Mapwar/Binaries/Win64/Mapwar.exe'
if ($District) { $District = (Resolve-Path -LiteralPath $District).Path }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root ('Saved/Tests/room-' + [Guid]::NewGuid().ToString('N')) }
$dir = (New-Item -Path $OutputDirectory -ItemType Directory).FullName
Write-Host "Room test results: $dir"
# A small saved district with distinct walkable height lets both processes exercise
# the normal pin installation path without downloading survey data during each build.
function New-PinFixture([string]$store) {
    $folder = Join-Path $store 'Library/35.4500010_139.6312340/auto-room-test'
    New-Item -Path $folder -ItemType Directory -Force | Out-Null
    $assets = Join-Path $root 'Content/District'
    foreach ($file in 'selector.png','chart.png','street.jpg','water.mesh') {
        Copy-Item -LiteralPath (Join-Path $assets $file) -Destination $folder
    }
    $revision = (Get-Content -LiteralPath (Join-Path $assets 'district.json') -Encoding UTF8 -Raw | ConvertFrom-Json).revision
    $metadata = @{latitude=35.4500010;longitude=139.6312340;revision=$revision} | ConvertTo-Json -Compress
    [IO.File]::WriteAllText((Join-Path $folder 'district.json'),$metadata)
    $nav = [IO.File]::ReadAllBytes((Join-Path $assets 'district.nav'))
    $nav[3] = [byte][char]'1'
    $cells = [BitConverter]::ToUInt32($nav,4)
    $cells *= $cells
    $heights = [single[]]::new($cells)
    for ($i=0; $i -lt $cells; $i++) { $heights[$i] = 6.5 }
    [Buffer]::BlockCopy($heights,0,$nav,8+$cells,$cells*4)
    [IO.File]::WriteAllBytes((Join-Path $folder 'district.nav'),$nav)
    $mesh = [IO.BinaryWriter]::new([IO.File]::Create((Join-Path $folder 'district.mesh')))
    try {
        $mesh.Write([Text.Encoding]::ASCII.GetBytes('MW03'))
        $mesh.Write([uint32]9)
        $mesh.Write([uint32]6)
        foreach ($xy in @((-250,-250),(250,-250),(250,250),(-250,-250),(250,250),(-250,250))) {
            foreach ($v in @($xy[0],$xy[1],6.5,0,0,0,0,1)) { $mesh.Write([single]$v) }
        }
        for ($i=1; $i -lt 9; $i++) { $mesh.Write([uint32]0) }
    } finally { $mesh.Dispose() }
}
$previous = $env:MAPWAR_RELAY_ONLY
$players = @()
try {
    if ($RelayOnly) { $env:MAPWAR_RELAY_ONLY='1' }
    if (($ShotTiming -or $Performance) -and !$RelayOnly) { $env:MAPWAR_RELAY_ONLY=$null }
    $roles = if ($Performance -or $ShotTiming) { 'host','guest' } else { 'host','guest','capacity' }
    foreach ($role in $roles) {
        $log = Join-Path $dir "$role.log"
        $suite = if ($ShotTiming) { 'Mapwar.Live.ShotConfirmation' } elseif ($Performance) { 'Mapwar.Live.RoomPerformance' } elseif ($role -eq 'capacity') { 'Mapwar.Capacity.TenSeats' } else { 'Mapwar.Online' }
        # Mute final audio output without disabling the mixer so room voice recording still passes silently.
        $cmd = "-RenderOffscreen -unattended -muteaudio -nosplash -windowed -ForceRes -ResX=1280 -ResY=720 -MapwarPairDir=`"$dir`" -ABSLOG=`"$log`" -ExecCmds=`"t.MaxFPS 45,Automation RunTests $suite`" -TestExit=`"Automation Test Queue Empty`""
        $profile = Join-Path $dir "$role-profile"
        if ($HostCharacter -and $role -eq 'host') { & (Join-Path $PSScriptRoot 'set_bench_character.ps1') $profile $HostCharacter }
        $report = Join-Path $dir "$role-report"
        $store = Join-Path $profile 'pin-store'
        if (!$Performance -and !$ShotTiming -and $role -ne 'capacity') { New-PinFixture $store }
        if ($ShotTiming) { $cmd += ' -MapwarMeasureShots' }
        if ($VisualNoText) { $cmd += ' -MapwarVisualNoText' }
        if ($ShotTiming -and $RelayOnly) { $cmd += ' -MapwarExpectRelay' }
        $cmd += " -UserDir=`"$profile`" -MapwarPinStore=`"$store`" -ReportExportPath=`"$report`""
        if ($role -eq 'host') { $cmd += ' -MapwarPairHost' }
        if ($District) { $cmd += " -MapwarDistrict=`"$District`"" }
        $players += Start-Process -FilePath $exe -ArgumentList $cmd -PassThru -WindowStyle Hidden
        if ($role -eq 'host') { continue }
        # Run the paired clients together, then give the independent capacity
        # scene its own render time on the shared GPU.
        foreach ($p in $players) {
            if (!$p.WaitForExit(170000)) { throw "Room test timed out. See $dir" }
            if ($p.ExitCode -ne 0) { throw "Room test exited with code $($p.ExitCode). See $dir" }
        }
    }
    foreach ($role in $roles) {
        $log = Join-Path $dir "$role.log"
        $report = Join-Path $dir "$role-report"
        $required = if ($ShotTiming) { 'Mapwar.Live.ShotConfirmation' } elseif ($Performance) { 'Mapwar.Live.RoomPerformance' } elseif ($role -eq 'capacity') { 'Mapwar.Capacity.TenSeats' } else { 'Mapwar.Online.ModeRules','Mapwar.Online.FountainGardenTeams','Mapwar.Online.ObservatoryTeams','Mapwar.Online.SabotageRooms','Mapwar.Online.TwoWindows','Mapwar.Online.WorldPin' }
        & (Join-Path $PSScriptRoot 'assert_automation.ps1') -ReportDirectory $report -RequiredTests $required -Log $log
    }
    Write-Host "Room tests passed. Results: $dir"
} finally {
    foreach ($p in $players) {
        if (!$p.HasExited) { $p.Kill(); $p.WaitForExit() }
        $p.Dispose()
    }
    $env:MAPWAR_RELAY_ONLY = $previous
    foreach ($name in 'invite','pin-invite','perf-invite','sabotage-invite','Observatory/invite','FountainGarden/invite') {
        $invite = Join-Path $dir $name
        if (Test-Path -LiteralPath $invite) { Remove-Item -LiteralPath $invite }
    }
}
