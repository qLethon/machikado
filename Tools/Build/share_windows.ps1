param([string]$WindowsFolder, [string]$PublishFolder)
$ErrorActionPreference = 'Stop'
if (!$WindowsFolder) {
    $WindowsFolder = Join-Path (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName 'Build/Pin/Windows'
}
$package = (Resolve-Path -LiteralPath $WindowsFolder).Path
$project = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
$outputFolder = if ($PublishFolder) { (Resolve-Path -LiteralPath $PublishFolder).Path } else { Split-Path $package }
$target = Join-Path $outputFolder ("Mapwar-Online-" + (Split-Path $package -Leaf) + ".zip")
$releaseId = $null
if ($PublishFolder -and $package -ne (Join-Path $outputFolder 'Windows')) {
    $releaseId = (Get-Item -LiteralPath $package).Parent.Name
    if ($releaseId -notmatch '^[a-f0-9]{32}$' -or $package -ne (Join-Path $outputFolder "Releases/$releaseId/Windows")) {
        throw "Unexpected published release directory: $package"
    }
}
$tempZip = "$target.$([Guid]::NewGuid().ToString('N')).tmp"
foreach ($file in 'Mapwar.exe','Mapwar/Binaries/Win64/Mapwar.exe','Mapwar/Binaries/Win64/mapwar-peer.exe',
                  'Mapwar/Binaries/DistrictBuilder/DistrictBuilder.exe','Mapwar/Binaries/DistrictBuilder/MapwarPrepare.exe',
                  'Mapwar/Content/Paks/Mapwar-Windows.utoc',
                  'ThirdParty/MapwarPeer-Licenses.zip') {
    if (!(Test-Path -LiteralPath (Join-Path $package $file))) { throw "Missing $file" }
}
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
try {
    # Ship a portable entry point and a file list so the first launch copies only
    # our payload, even if someone extracted it directly into their Downloads.
    $commit = & git -C $project rev-parse HEAD
    if ($LASTEXITCODE -or $commit -cnotmatch '^[a-f0-9]{40}$') { throw 'Cannot identify the packaged commit.' }
    $updaterFolder = Join-Path $package 'Tools/Update'
    [IO.Directory]::CreateDirectory($updaterFolder) | Out-Null
    Copy-Item -LiteralPath (Join-Path $project 'Play-UE.cmd') -Destination (Join-Path $package 'Play-UE.cmd') -Force
    Copy-Item -LiteralPath (Join-Path $project 'Tools/Update/run_windows.ps1') -Destination $updaterFolder -Force
    $files = @(foreach ($f in Get-ChildItem -LiteralPath $package -Recurse -File) {
        $rel = $f.FullName.Substring($package.Length + 1).Replace('\','/')
        if ($rel -match '(^|/)(Saved|Intermediate|DerivedDataCache)/' -or $f.Extension -in '.pdb','.log' -or $rel -like 'Manifest_*' -or $rel -eq 'machikado-release.json') { continue }
        $rel
    })
    $marker = 'machikado-release.json'
    $metadata = [ordered]@{schema=1; commit=$commit; built_utc=[DateTime]::UtcNow.ToString('o'); files=$files}
    [IO.File]::WriteAllText((Join-Path $package $marker),($metadata | ConvertTo-Json -Depth 3),[Text.UTF8Encoding]::new($false))
    $zip = [IO.Compression.ZipFile]::Open($tempZip,[IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($rel in @($files) + $marker) {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path $package $rel),$rel,[IO.Compression.CompressionLevel]::Fastest) | Out-Null
        }
    } finally { $zip.Dispose() }
    # Readers or a sync client can briefly hold the previous ZIP open on Windows.
    $deadline = [DateTime]::UtcNow.AddSeconds(30)
    while ($true) {
        try {
            if ([IO.File]::Exists($target)) { [IO.File]::Replace($tempZip,$target,[System.Management.Automation.Language.NullString]::Value) }
            else { [IO.File]::Move($tempZip,$target) }
            break
        } catch [IO.IOException] {
            if ([DateTime]::UtcNow -ge $deadline -or ![IO.File]::Exists($tempZip)) { throw }
            Start-Sleep -Milliseconds 500
        }
    }
    if ($PublishFolder) {
        $pointer = Join-Path $outputFolder 'active-release.txt'
        if ($releaseId) {
            $newPointer = "$pointer.$releaseId.tmp"
            [IO.File]::WriteAllText($newPointer,$releaseId,[Text.Encoding]::ASCII)
            if ([IO.File]::Exists($pointer)) { [IO.File]::Replace($newPointer,$pointer,[System.Management.Automation.Language.NullString]::Value) }
            else { [IO.File]::Move($newPointer,$pointer) }
        } elseif ([IO.File]::Exists($pointer)) { [IO.File]::Delete($pointer) }
    }
    Get-Item -LiteralPath $target | Select-Object FullName,Length
} finally {
    if (Test-Path -LiteralPath $tempZip) { Remove-Item -LiteralPath $tempZip }
}
