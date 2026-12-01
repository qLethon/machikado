param(
    [string]$EnginePath,
    [string]$District,
    [ValidateSet('Dev','Pin')][string]$ArchiveName,
    [ref]$ArchivedWindows,
    [switch]$RoomTest,
    [switch]$Editor,
    [switch]$GameTargetOnly
)
$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
$gameVersion = [DateTime]::UtcNow.ToString("'v'yyyy.MM.dd-HHmmss'Z'")
if ((Test-Path -LiteralPath (Join-Path $root '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)) {
    $revision = & git -C $root show -s --abbrev=8 '--format=%cs+%h' HEAD
    if ($LASTEXITCODE) { throw 'Could not read the game revision.' }
    $gameVersion = 'v' + $revision.Replace('-', '.')
    $changes = & git -C $root status --porcelain --untracked-files=normal
    if ($LASTEXITCODE) { throw 'Could not check the game revision for local changes.' }
    if ($changes) { $gameVersion += '-dev' }
}
# District files are staged in the game's pak, including when it runs on a PC without Git.
$stamp = Join-Path $root 'Content/District/build-version.txt'
if (![IO.File]::Exists($stamp) -or [IO.File]::ReadAllText($stamp) -cne $gameVersion) {
    [IO.File]::WriteAllText($stamp, $gameVersion, [Text.Encoding]::ASCII)
}
Write-Host "Game version: $gameVersion"
$pinWorker = Join-Path $root 'Binaries/DistrictBuilder/DistrictBuilder.exe'
if (Get-Command uv -ErrorAction SilentlyContinue) {
    & uv run (Join-Path $root 'Tools/package_pin_worker.py')
    if ($LASTEXITCODE) { throw "Could not build the district generator ($LASTEXITCODE)." }
} elseif (!(Test-Path -LiteralPath $pinWorker)) {
    throw 'Install uv to build the in-game district generator.'
}
$version = & $pinWorker --revision
if ($LASTEXITCODE -or $version -notmatch '^[0-9a-f]{12}$') { throw 'Cannot read the district generator revision.' }
$defaultManifest = Join-Path $root 'Content/District/district.json'
$bundledRevision = if (Test-Path -LiteralPath $defaultManifest) {
    (Get-Content -LiteralPath $defaultManifest -Encoding UTF8 -Raw | ConvertFrom-Json).revision
}
if ($bundledRevision -ne "auto-$version") {
    Write-Host 'Updating the bundled map using the pin generator...'
    & uv run (Join-Path $root 'Tools/build_district.py')
    if ($LASTEXITCODE) { throw 'Could not regenerate the bundled district.' }
}
& py -3 (Join-Path $root 'Tools/prepare_district.py') (Join-Path $root 'Content/District')
if ($LASTEXITCODE) { throw 'Could not prepare district render and collision data.' }
$mapArgs = @()
if ($District) {
    $folder = (Resolve-Path -LiteralPath $District).Path
    if (!(Test-Path -LiteralPath (Join-Path $folder 'district.nav'))) { throw "Missing district.nav in $folder" }
    $mapArgs += "-MapwarDistrict=`"$folder`""
}
$paths = & (Join-Path $PSScriptRoot 'unreal_paths.ps1') -Root $root
$projectRoot = $paths.Project
# UE's trace events include compiler source filenames. Compile distributable games
# from a stable, profile-independent path while keeping the existing test stage.
if ($ArchiveName -and ($projectRoot -match '(?i)^[A-Z]:[\\/]Users[\\/]' -or $projectRoot.StartsWith($env:USERPROFILE + '\',[StringComparison]::OrdinalIgnoreCase))) {
    $digest = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($root.ToUpperInvariant()))
    $key = [BitConverter]::ToString($digest).Replace('-','').Substring(0,16)
    $projectRoot = Join-Path ([Environment]::GetFolderPath('CommonApplicationData')) "MapwarBuild\Project-$key"
}
# MSVC reads UBT's UTF-8 response files using the system code page on this PC.
# Keep compiler intermediates on an ASCII path and share all editable project directories.
if ($projectRoot -ne $root) {
    New-Item -ItemType Directory -Force -Path $projectRoot | Out-Null
    $shared = @('Source','Content','Config')
    if ($ArchiveName) {
        New-Item -ItemType Directory -Force -Path (Join-Path $root 'Build') | Out-Null
        $shared += 'Build'
    }
    foreach ($name in $shared) {
        $source = Join-Path $root $name
        $link = Join-Path $projectRoot $name
        if (!(Test-Path -LiteralPath $link)) {
            New-Item -ItemType Junction -Path $link -Target $source | Out-Null
        } elseif ((Get-Item -LiteralPath $link).Target -notcontains $source) {
            throw "Unexpected directory in the build workspace: $link"
        }
    }
    $original = Join-Path $root 'Mapwar.uproject'
    $workerLink = Join-Path $projectRoot 'Binaries/DistrictBuilder'
    if (!(Test-Path -LiteralPath $workerLink)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $workerLink) | Out-Null
        New-Item -ItemType Junction -Path $workerLink -Target (Join-Path $root 'Binaries/DistrictBuilder') | Out-Null
    }
    $copy = Join-Path $projectRoot 'Mapwar.uproject'
    if (!(Test-Path -LiteralPath $copy) -or (Get-FileHash $original).Hash -ne (Get-FileHash $copy).Hash) {
        Copy-Item -LiteralPath $original -Destination $copy
    }
}
$project = Join-Path $projectRoot 'Mapwar.uproject'
$manifest = Join-Path $env:ProgramData 'Epic\UnrealEngineLauncher\LauncherInstalled.dat'
$candidates = @($EnginePath, $env:UE_ROOT)
if (Test-Path -LiteralPath $manifest) {
    $installed = (Get-Content -LiteralPath $manifest -Encoding UTF8 -Raw | ConvertFrom-Json).InstallationList
    $candidates += @($installed | Where-Object { $_.AppName -eq 'UE_5.8' } | ForEach-Object InstallLocation)
    $candidates += @($installed | Where-Object { $_.AppName -like 'UE_5.*' } | Sort-Object AppName -Descending | ForEach-Object InstallLocation)
}
$candidates += @(Get-ChildItem -Path "$env:ProgramFiles\Epic Games\UE_5.*" -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | ForEach-Object FullName)
$engine = $candidates | Where-Object { $_ -and (Test-Path -LiteralPath (Join-Path $_ 'Engine\Binaries\Win64\UnrealEditor.exe')) } | Select-Object -First 1
if (!$engine) { throw 'Install UE5 from the Epic Games Launcher, or pass -EnginePath with the installed engine directory.' }
if ($ArchiveName) {
    $enginePython = Join-Path $engine 'Engine/Binaries/ThirdParty/Python3/Win64/python.exe'
    & $enginePython (Join-Path $root 'Tools/CharacterMesh/publish.py')
    if ($LASTEXITCODE) { throw 'Could not prepare the playable character meshes.' }
    & $enginePython (Join-Path $root 'Tools/Test/test_runner_eyes.py')
    if ($LASTEXITCODE) { throw 'Runner eye geometry failed validation.' }
}
$build = Join-Path $engine 'Engine\Build\BatchFiles\Build.bat'
$editorExe = Join-Path $engine 'Engine\Binaries\Win64\UnrealEditor.exe'
$commandlet = Join-Path $engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
if ($GameTargetOnly) {
    & $build Mapwar Win64 Development "-Project=$project" -WaitMutex
    if ($LASTEXITCODE) { throw "Game target build failed ($LASTEXITCODE)." }
    return
}
& $build MapwarEditor Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE) { throw "UnrealBuildTool failed ($LASTEXITCODE). See the build error above." }
if ($projectRoot -ne $root) {
    $bin = Join-Path $root 'Binaries\Win64'
    New-Item -ItemType Directory -Force -Path $bin | Out-Null
    foreach ($name in 'UnrealEditor-Mapwar.dll','UnrealEditor.modules','MapwarEditor.target','mapwar-peer.exe') {
        $product = Join-Path $projectRoot "Binaries\Win64\$name"
        if (Test-Path -LiteralPath $product) { Copy-Item -LiteralPath $product -Destination $bin -Force }
    }
}
$script = Join-Path $projectRoot 'Content\Python\init_unreal.py'
& $commandlet $project -run=pythonscript "-script=$script" -unattended -nosplash -nullrhi -stdout
if ($LASTEXITCODE -or !(Test-Path -LiteralPath (Join-Path $root 'Content\Generated\M_District.uasset'))) { throw 'The district material could not be prepared.' }
if ($ArchiveName) {
    $archive = Join-Path $projectRoot "Build\$ArchiveName"
    $stage = $paths.Stage
    $uat = Join-Path $engine 'Engine\Build\BatchFiles\RunUAT.bat'
    $common = @('-WaitForUATMutex', 'BuildCookRun', "-project=$project", '-noP4', '-platform=Win64',
                '-clientconfig=Development', '-pak', "-stagingdirectory=$stage", '-utf8output')
    $cookOptions = @()
    if ($ArchiveName -eq 'Dev') { $cookOptions += '-cookincremental' }
    & $uat @common -build -cook @cookOptions -map=/Engine/Maps/Entry -stage -package -prereqs
    if ($LASTEXITCODE) { throw "Windows packaging failed ($LASTEXITCODE)." }
    # User*.ini files are private editor overrides. The packaging key denylist
    # also strips this value from the merged configuration the client receives.
    $privateConfig = Get-ChildItem -LiteralPath (Join-Path $root 'Config') -Filter 'Default*.ini' -Recurse -File |
        Select-String -Pattern '^\s*SecurityToken\s*=\s*[^\s;]+' -List
    if ($privateConfig) { throw 'An editor-generated security token is present in the project configuration. Stopping before archive.' }
    $candidate = Join-Path $stage 'Windows'
    & (Join-Path $PSScriptRoot 'assert_game_catalog.ps1') -WindowsFolder $candidate -UnrealPak (Join-Path $engine 'Engine/Binaries/Win64/UnrealPak.exe')
    & (Join-Path $root 'Tools/Test/test_game.ps1') -WindowsFolder $candidate -District $District -RoomTest:$RoomTest -GameArgs "-MapwarExpectedVersion=$gameVersion"
    # Archive the tested stage without running the compiler, cooker or staging again.
    $archiveRoot = $archive
    $canonicalWindows = Join-Path $root "Build/$ArchiveName/Windows"
    $runningPin = {
        $bootstrap = Join-Path $canonicalWindows 'Mapwar.exe'
        $game = Join-Path $canonicalWindows 'Mapwar/Binaries/Win64/Mapwar.exe'
        @(Get-Process -Name Mapwar -ErrorAction SilentlyContinue | Where-Object { $_.Path -in $bootstrap,$game }).Count -gt 0
    }
    if ($ArchiveName -eq 'Pin' -and (& $runningPin)) {
        $archive = Join-Path $archiveRoot ('Releases/' + [guid]::NewGuid().ToString('N'))
    }
    & $uat @common -skipcook -skipstage -skippak -skippackage -archive "-archivedirectory=$archive"
    if ($LASTEXITCODE -and $ArchiveName -eq 'Pin' -and $archive -eq $archiveRoot -and (& $runningPin)) {
        $archive = Join-Path $archiveRoot ('Releases/' + [guid]::NewGuid().ToString('N'))
        & $uat @common -skipcook -skipstage -skippak -skippackage -archive "-archivedirectory=$archive"
    }
    if ($LASTEXITCODE) { throw "Archiving the verified Windows build failed ($LASTEXITCODE)." }
    $windows = Join-Path $archive 'Windows'
    if (!(Test-Path -LiteralPath $windows -PathType Container)) { throw "Missing Windows package in $archive." }
    Copy-Item -LiteralPath (Join-Path $root 'ThirdParty') -Destination $windows -Recurse -Force
    Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination $windows -Force
    foreach ($relative in 'Docs/Playing.md','Docs/Development.md','Docs/images/toycast-factory.png') {
        $targetFile = Join-Path $windows $relative
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($targetFile)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $root $relative) -Destination $targetFile -Force
    }
    if ($ArchivedWindows) {
        $relativeArchive = $archive.Substring($archiveRoot.Length).TrimStart('\','/')
        $publishedRoot = Join-Path $root "Build/$ArchiveName"
        if ($relativeArchive) { $publishedRoot = Join-Path $publishedRoot $relativeArchive }
        $ArchivedWindows.Value = Join-Path $publishedRoot 'Windows'
    }
} elseif ($Editor) {
    & $editorExe $project @mapArgs
} else {
    & $editorExe $project '/Engine/Maps/Entry?game=/Script/Mapwar.MapwarMode' -game -windowed -ResX=1280 -ResY=720 @mapArgs
}
