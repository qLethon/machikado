param(
    [string]$WindowsFolder,
    [string]$District,
    [ValidatePattern('^Mapwar(?:\.[A-Za-z0-9_-]+)*$')][string]$Suite = 'Mapwar.Gameplay',
    [string]$GameArgs,
    [string]$BenchCharacter,
    [string]$IndoorProbe,
    [switch]$RoomTest,
    [switch]$Interactive
)
$ErrorActionPreference = 'Stop'
if ($BenchCharacter -and $Suite -notin 'Mapwar.Live.SoloPerformance','Mapwar.Live.RoomPerformance') {
    throw '-BenchCharacter selects the local solo player or the room benchmark host.'
}
if ($GameArgs -match '(?:^|\s)"?-(?:ExecCmds|TestExit|ReportExportPath|ABSLOG|UserDir|MapwarPinStore|MapwarDistrict)(?:=|\s|$)') {
    throw 'Use -Suite and -District to select the test. This runner manages its own profile, pin store and report.'
}
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
if (!$WindowsFolder) { $WindowsFolder = Join-Path $root 'Build/Dev/Windows' }
$exe = (Get-Item -LiteralPath (Join-Path $WindowsFolder 'Mapwar/Binaries/Win64/Mapwar.exe')).FullName
$worker = (Get-Item -LiteralPath (Join-Path $WindowsFolder 'Mapwar/Binaries/DistrictBuilder/DistrictBuilder.exe')).FullName
$revision = & $worker --revision
if ($LASTEXITCODE -ne 0 -or $revision -notmatch '^[0-9a-f]{12}$') {
    throw "The staged pin generator could not read its generation sources: $worker"
}
Write-Host "Testing pin generator $revision"
$run = (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$results = Join-Path $root "Saved/Tests/$run"
New-Item -ItemType Directory -Path $results | Out-Null
if ($Suite -in 'Mapwar.Live.RoomPerformance','Mapwar.Live.ShotConfirmation') {
    $performance = $Suite -eq 'Mapwar.Live.RoomPerformance'
    foreach ($route in 'direct','relay') {
        & (Join-Path $PSScriptRoot 'test_room.ps1') -WindowsFolder $WindowsFolder -District $District -Performance:$performance -ShotTiming:(!$performance) -HostCharacter $BenchCharacter -RelayOnly:($route -eq 'relay') -OutputDirectory (Join-Path $results $route)
    }
    return
}
$log = Join-Path $results 'gameplay.log'
$report = Join-Path $results 'report'
$profile = Join-Path $results 'profile'
if ($BenchCharacter) { & (Join-Path $PSScriptRoot 'set_bench_character.ps1') $profile $BenchCharacter }
Write-Host "Testing $Suite in $exe"
Write-Host "Test results: $results"
# UE uses substring matching by default. Include the exact leaf and its dot-delimited descendants.
$filter = '^' + $Suite + '$+StartsWith:' + $Suite
$store = Join-Path $profile 'pin-store'
$arguments = @(
    "-ExecCmds=`"t.MaxFPS 45,Automation RunTests $filter`"",
    '-TestExit="Automation Test Queue Empty"', "-ABSLOG=`"$log`"",
    "-ReportExportPath=`"$report`"", "-UserDir=`"$profile`"", "-MapwarPinStore=`"$store`""
)
if ($Interactive) {
    if ($RoomTest) { throw 'Interactive capture and automated room tests use separate sessions.' }
    # Manual filming uses the verified game in place with an isolated profile.
    # It has no automation report and is never reported as an automated test pass.
    $arguments = @('-ExecCmds="t.MaxFPS 45"', "-ABSLOG=`"$log`"", "-UserDir=`"$profile`"", "-MapwarPinStore=`"$store`"")
}
if ($District) {
    $District = (Resolve-Path -LiteralPath $District).Path
    if (!(Test-Path -LiteralPath (Join-Path $District 'district.nav'))) { throw "Missing district.nav in $District" }
    $arguments += "-MapwarDistrict=`"$District`""
}
if ($IndoorProbe) {
    $probe = Get-Item -LiteralPath $IndoorProbe
    if ($probe.PSIsContainer) { throw "Expected an indoor probe file: $IndoorProbe" }
    $arguments += "-MapwarIndoorProbe=`"$($probe.FullName)`""
}
if ($Suite -eq 'Mapwar.Capture.CharacterHair') {
    # Each recorded pose advances movement by 1/30 s. Skinning and hair inertia read the world delta.
    $arguments += '-UseFixedTimeStep','-FPS=30'
}
if ($GameArgs) { $arguments += $GameArgs }
$arguments += '-nosplash','-windowed','-ForceRes','-ResX=1280','-ResY=720'
# Mute final audio output without disabling the mixer so audio-recording tests still pass silently.
if (!$Interactive) { $arguments += '-RenderOffscreen','-unattended','-muteaudio' }
$windowStyle = if ($Interactive) { 'Normal' } else { 'Hidden' }
$game = Start-Process -FilePath $exe -ArgumentList $arguments -PassThru -WindowStyle $windowStyle
try {
    $timeout = if ($Interactive) { 600000 } else { 180000 }
    if (!$game.WaitForExit($timeout)) { throw "Gameplay session timed out. See $log" }
    if ($game.ExitCode -ne 0) { throw "Game exited with code $($game.ExitCode). See $log" }
} finally {
    if (!$game.HasExited) { $game.Kill(); $game.WaitForExit() }
    $game.Dispose()
}
if ($Interactive) { Write-Host "Interactive capture finished. Results: $results"; return }
$required = if ($Suite -eq 'Mapwar.Gameplay') { 'Mapwar.Gameplay.District','Mapwar.Gameplay.StreetFloor' }
& (Join-Path $PSScriptRoot 'assert_automation.ps1') -ReportDirectory $report -Suite $Suite -RequiredTests $required -Log $log
if ($RoomTest) {
    $hideRoomText = $GameArgs -match '(?:^|\s)"?-MapwarVisualNoText"?(?=\s|$)'
    & (Join-Path $PSScriptRoot 'test_room.ps1') -WindowsFolder $WindowsFolder -RelayOnly -District $District -OutputDirectory (Join-Path $results 'room') -VisualNoText:$hideRoomText
}
