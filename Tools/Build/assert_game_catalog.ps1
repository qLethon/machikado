param(
    [Parameter(Mandatory)][string]$WindowsFolder,
    [Parameter(Mandatory)][string]$UnrealPak
)
$ErrorActionPreference = 'Stop'
$district = Join-Path $WindowsFolder 'Mapwar/Content/District'
foreach ($name in 'Props','Stages') {
    if (Test-Path -LiteralPath (Join-Path $district $name)) {
        throw "The main game contains a loose Builder catalog ($name)."
    }
}
$pakDir = Join-Path $WindowsFolder 'Mapwar/Content/Paks'
$paks = @(Get-ChildItem -LiteralPath $pakDir -Filter '*.pak' -File)
if (!$paks.Count) { throw "No game pak found in $pakDir." }
$foundDistrict = $false
foreach ($pak in $paks) {
    $entries = & $UnrealPak $pak.FullName -List
    if ($LASTEXITCODE) { throw "Could not inspect $($pak.Name) ($LASTEXITCODE)." }
    if ($entries -match '"/?(?:[^"]*/)?Content/District/(Props|Stages)/[^"]+"\s+offset:') {
        throw "The main game pak $($pak.Name) contains Builder catalog files."
    }
    if ($entries -match '"/?(?:[^"]*/)?Content/District/district\.mesh"\s+offset:') {
        $foundDistrict = $true
    }
}
if (!$foundDistrict) { throw 'The main game no longer includes its bundled district mesh.' }
Write-Host 'Verified that the Windows game includes the bundled district, but not the Builder catalogs.'
