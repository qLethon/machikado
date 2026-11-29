[CmdletBinding(DefaultParameterSetName='Play')]
param(
    [string]$EnginePath,
    [string]$District,
    [Parameter(Mandatory, ParameterSetName='Package')][switch]$Package,
    [Parameter(Mandatory, ParameterSetName='Check')][switch]$Check,
    [Parameter(Mandatory, ParameterSetName='Test')][switch]$Test,
    [Parameter(ParameterSetName='Test')][string]$Suite = 'Mapwar.Gameplay',
    [Parameter(ParameterSetName='Test')][string]$GameArgs,
    [Parameter(ParameterSetName='Test')][ValidateSet('runner','lumen','nox')][string]$BenchCharacter,
    [Parameter(ParameterSetName='Test')][string]$IndoorProbe,
    [Parameter(ParameterSetName='Test')][switch]$Interactive,
    [Parameter(Mandatory, ParameterSetName='Editor')][switch]$Editor,
    [Parameter(Mandatory, ParameterSetName='Compile')][switch]$GameTargetOnly,
    [Parameter(ParameterSetName='Check')][Parameter(ParameterSetName='Package')][Parameter(ParameterSetName='Test')][switch]$RoomTest,
    [Parameter(ParameterSetName='Play')][Parameter(ParameterSetName='Editor')][Parameter(ParameterSetName='Compile')]
    [Parameter(ParameterSetName='Check')][Parameter(ParameterSetName='Package')][switch]$BuildPeer,
    [switch]$AllowConcurrentPlay
)
$ErrorActionPreference = 'Stop'
# Every entry point either builds the game or runs an automated test before launch.
if (!$AllowConcurrentPlay) {
    $liveGames = @(Get-Process Mapwar -ErrorAction SilentlyContinue)
    if ($liveGames.Count) {
        $processIds = ($liveGames | ForEach-Object Id) -join ', '
        throw "Mapwar is running (PID $processIds). Close the game before building or testing so gameplay does not stutter."
    }
}
$buildArgs = @{ EnginePath = $EnginePath; District = $District; Editor = $Editor; GameTargetOnly = $GameTargetOnly; RoomTest = $RoomTest }
$build = Join-Path $PSScriptRoot 'Tools/Build/build_unreal.ps1'
if ($Check -or $Package -or $Test) {
    $buildArgs.ArchiveName = if ($Package) { 'Pin' } else { 'Dev' }
}

# BuildCookRun uses the same staging directory for both outputs. Keep the lock through testing and archiving.
$lock = $null
if ($buildArgs.ArchiveName) {
    $paths = & (Join-Path $PSScriptRoot 'Tools/Build/unreal_paths.ps1') -Root $PSScriptRoot
    $lock = [Threading.Mutex]::new($false, $paths.Mutex)
    Write-Host 'Waiting for the Mapwar build workspace...'
    try { [void]$lock.WaitOne() } catch [Threading.AbandonedMutexException] { }
}
try {
    if ($buildArgs.ArchiveName) {
        $windows = Join-Path $PSScriptRoot "Build/$($buildArgs.ArchiveName)/Windows"
        if ($Package) { $buildArgs.ArchivedWindows = [ref]$windows }
    }
    if ($BuildPeer) { & (Join-Path $PSScriptRoot 'Tools/Build/build_peer.ps1') }
    if (!$Test) { & $build @buildArgs }
    if ($buildArgs.ArchiveName) {
        if ($Test) {
            & (Join-Path $PSScriptRoot 'Tools/Test/test_game.ps1') -WindowsFolder $windows -District $District -Suite $Suite -GameArgs $GameArgs -BenchCharacter $BenchCharacter -IndoorProbe $IndoorProbe -RoomTest:$RoomTest -Interactive:$Interactive
        }
        if ($Package) {
            & (Join-Path $PSScriptRoot 'Tools/Build/share_windows.ps1') -WindowsFolder $windows -PublishFolder (Join-Path $PSScriptRoot 'Build/Pin')
        }
        Write-Host "Verified Windows build: $windows"
    }
} finally {
    if ($lock) { $lock.ReleaseMutex(); $lock.Dispose() }
}
