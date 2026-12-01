param([string]$EnginePath = $env:UE_ROOT)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$editor=Join-Path $PSScriptRoot 'Editor'
$uproject=Join-Path $editor 'MapwarBuilder.uproject'
$archive=Join-Path $root 'Build/MapBuilder'
if (!$EnginePath) { throw 'Set UE_ROOT to the installed UE 5.8 directory.' }
if (Get-Process MapwarBuilder -ErrorAction SilentlyContinue) { throw 'Close MapwarBuilder first.' }

# Import only reusable character rendering, key handling and glyph drawing.
# No controller, lobby, game module, or build configuration is imported.
$engineParts=@('MapwarRunner.h','MapwarRunner.cpp','MapwarBodyMesh.h','MapwarBodyMesh.cpp',
    'RunnerModel.cpp','CharacterMotion.cpp','MotionBank.cpp','ToyArmory.cpp','KeyBindings.cpp',
    'PlayerProfiles.cpp','VisualUI.cpp')
$shared=Join-Path $editor 'Source/BuilderEditor/Shared'
New-Item -ItemType Directory -Force -Path $shared | Out-Null
foreach($name in $engineParts) {
    Copy-Item -LiteralPath (Join-Path $root "Source/Mapwar/$name") -Destination $shared -Force
}
$content=Join-Path $editor 'Content'
foreach($folder in 'Generated','District/FPS') {
    New-Item -ItemType Directory -Force -Path (Join-Path $content $folder) | Out-Null
}
foreach($group in 'Stages','Props') {
    $link=Join-Path $content "District/$group"
    $origin=Join-Path $root "Content/District/$group"
    if (!(Test-Path -LiteralPath $link)) {
        New-Item -ItemType Junction -Path $link -Target $origin | Out-Null
    } elseif ((Get-Item -LiteralPath $link).Target -notcontains $origin) {
        throw "Unexpected catalog link: $link"
    }
}
foreach($file in 'room-font.ttf','weapon-icons.png') {
    Copy-Item -LiteralPath (Join-Path $root "Content/District/$file") -Destination (Join-Path $content 'District') -Force
}
Get-ChildItem -LiteralPath (Join-Path $root 'Content/District/FPS') -File |
    Where-Object { $_.Name -match '^(runner|lumen|nox|toy-.+)\.glb$|^motion-.+\.bin$|^marker-.+\.png$' } |
    Copy-Item -Destination (Join-Path $content 'District/FPS') -Force
Get-ChildItem -LiteralPath (Join-Path $root 'Content/Generated') -File |
    Where-Object { $_.Name -match '^M_(SurveyPhoto|District|DistrictBoundary|CharacterPortrait|CharacterPortraitSkinned|ToyEnamel|PulseFlash)\.uasset$|^step_.+\.uasset$|^weapon_.+_(draw|[1-4])\.uasset$|^weapon_(rocket|grenade)_blast\.uasset$|^feedback_(jump_pad|reload_start|reload_ready|overheat|spin_up|empty_trigger)\.uasset$' } |
    Copy-Item -Destination (Join-Path $content 'Generated') -Force

$uat=Join-Path $EnginePath 'Engine/Build/BatchFiles/RunUAT.bat'
$stage=Join-Path $editor 'Saved/StagedBuilds'
& $uat -WaitForUATMutex BuildCookRun "-project=$uproject" -target=MapwarBuilder -noP4 -platform=Win64 -clientconfig=Development -utf8output -build -cook -cookincremental -map=/Engine/Maps/Entry -pak -stage -package "-stagingdirectory=$stage" -archive "-archivedirectory=$archive"
if ($LASTEXITCODE) { throw "MapwarBuilder build failed ($LASTEXITCODE)." }
$exe=Join-Path $archive 'Windows/MapwarBuilder.exe'
if (!(Test-Path -LiteralPath $exe)) { throw "Builder launcher was not staged: $exe" }
Write-Host $exe
