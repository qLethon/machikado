param([switch]$VisualNoText,[string]$ReferenceMap)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$exe=(Get-Item -LiteralPath (Join-Path $root 'Build/MapBuilder/Windows/MapwarBuilder/Binaries/Win64/MapwarBuilder.exe')).FullName
if (Get-Process Mapwar,MapwarBuilder -ErrorAction SilentlyContinue) { throw 'Close Mapwar and MapwarBuilder first.' }
$run='Builder-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$out=Join-Path $root "Saved/Tests/$run"
New-Item -ItemType Directory -Path $out | Out-Null
$log=Join-Path $out 'gameplay.log'
$report=Join-Path $out 'report'
$profile=Join-Path $out 'profile'
if ($ReferenceMap) {
    $fixture=(Get-Item -LiteralPath $ReferenceMap).FullName
    $reference=Join-Path $profile 'Saved/MapBuilder'
    New-Item -ItemType Directory -Path $reference -Force | Out-Null
    Copy-Item -LiteralPath $fixture -Destination (Join-Path $reference 'RegressionReference.json')
}
$args=@('-ExecCmds="t.MaxFPS 45,Automation RunTests Mapwar.BuilderApp.Tool"',
    '-TestExit="Automation Test Queue Empty"', "-ABSLOG=`"$log`"", "-ReportExportPath=`"$report`"",
    "-UserDir=`"$profile`"", '-nosplash','-windowed','-ForceRes','-ResX=1280','-ResY=720','-RenderOffscreen','-unattended')
if ($VisualNoText) { $args += '-MapwarVisualNoText' }
Write-Host "Builder test results: $out"
$game=Start-Process -FilePath $exe -ArgumentList $args -WindowStyle Hidden -PassThru
try {
    if (!$game.WaitForExit(180000)) { throw "Builder test timed out. See $log" }
    if ($game.ExitCode -ne 0) { throw "Builder exited with code $($game.ExitCode). See $log" }
} finally {
    if (!$game.HasExited) { $game.Kill(); $game.WaitForExit() }
    $game.Dispose()
}
& (Join-Path $root 'Tools/Test/assert_automation.ps1') -ReportDirectory $report -Suite 'Mapwar.BuilderApp' -Log $log

