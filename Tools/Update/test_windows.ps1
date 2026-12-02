# Run with Windows PowerShell. Uses small fixture files, never an executable game.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'run_windows.ps1')
$officialLatest = (Get-Command Get-LatestRelease).ScriptBlock
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
function Assert($Condition,[string]$Text) {
    if (!$Condition) { throw $Text }
    Write-Host "PASS $Text"
}
function Write-Fixture([string]$Folder,[string]$Commit,[string]$Built) {
    $files = @($RequiredFiles) + 'Mapwar/Content/Paks/sample.txt'
    foreach ($name in $files) {
        $file = Get-PayloadPath $Folder $name
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file)) | Out-Null
        [IO.File]::WriteAllText($file,"$Commit fixture $name")
    }
    $metadata = @{schema=1; commit=$Commit; built_utc=$Built; files=$files}
    [IO.File]::WriteAllText((Join-Path $Folder $Marker),($metadata | ConvertTo-Json))
}
function New-FixtureZip([string]$Source,[string]$Archive) {
    $zip=[IO.Compression.ZipFile]::Open($Archive,[IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in Get-ChildItem -LiteralPath $Source -File -Recurse) {
            $rel=$file.FullName.Substring($Source.Length+1).Replace('\','/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,$rel)
        }
    } finally { $zip.Dispose() }
}
function Get-LatestRelease {
    if ($null -eq $script:offer) { throw 'Offline fixture' }
    return $script:offer
}
function Save-Asset($Release,[string]$Name,[string]$Destination,[string]$StatusPath='',[string]$CancelPath='') {
    if ($CancelPath -and [IO.File]::Exists($CancelPath)) { throw 'Update cancelled.' }
    if ($Name -eq "$ArchiveName.sha256") {
        [IO.File]::WriteAllText($Destination,((Get-FileHash -LiteralPath $script:asset).Hash+"  $ArchiveName"))
    } else {
        $script:downloads++
        [IO.File]::Copy($script:asset,$Destination,$true)
        if ($StatusPath) {
            Write-UpdateStatus $StatusPath 'downloading' 100 $Release.size $Release.size $Release.commit ([string]$Release.tag) ''
        }
    }
}
$fixtureRoot = Join-Path ([IO.Path]::GetTempPath()) ('machikado-update-test-'+[guid]::NewGuid().ToString('N'))
$fixtureRoot = [IO.Path]::GetFullPath($fixtureRoot)
$seed = Join-Path $fixtureRoot 'portable'
$root = Join-Path $fixtureRoot 'install'
$source = Join-Path $fixtureRoot 'next'
$script:asset = Join-Path $fixtureRoot $ArchiveName
$script:offer = $null
$script:downloads = 0
$first = '1'*40
$second = '2'*40
$third = '3'*40
$current = Join-Path $root 'Windows'
$old = Join-Path $root 'previous'
try {
    [IO.Directory]::CreateDirectory($root) | Out-Null
    Write-Fixture $seed $first '2026-01-01T00:00:00Z'
    $savedRel='Mapwar/Saved/Config/personal.txt'
    $saved=Join-Path $seed $savedRel
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($saved)) | Out-Null
    [IO.File]::WriteAllText($saved,'original settings')
    [IO.File]::WriteAllText((Join-Path $seed 'unrelated.txt'),'personal download')
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $first) 'Offline first launch installs from the supplied ZIP'
    Assert (!(Test-Path (Join-Path $current 'unrelated.txt'))) 'Files alongside an extracted ZIP stay private'
    Assert ([IO.File]::ReadAllText((Join-Path $current $savedRel)) -eq 'original settings') 'Previous portable game state is imported on first launch'
    [IO.File]::WriteAllText((Join-Path $current $savedRel),'new settings')
    Write-Fixture $source $second '2026-02-01T00:00:00Z'
    New-FixtureZip $source $script:asset
    $script:offer=@{commit=$second; published=[DateTimeOffset]'2026-02-02T00:00:00Z'; size=(Get-Item $script:asset).Length; hash='a'*64}
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $first -and !(Test-Path $old)) 'SHA-256 failure leaves the installed application intact'
    $failed=$false
    try { Install-WindowsRelease $root $seed -RequireUpdate } catch { $failed=$true }
    Assert $failed 'UpdateOnly returns an error when a known update fails verification'
    $script:offer.hash=''
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $second -and (Read-Release $old).commit -eq $first) 'A verified release replaces the same stable Windows directory'
    Assert ([IO.File]::ReadAllText((Join-Path $current $savedRel)) -eq 'new settings') 'Updated build retained player data'
    $before=$script:downloads
    Install-WindowsRelease $root $seed
    Assert ($script:downloads -eq $before) 'Same release and an older portable ZIP cause no second download'
    $script:offer=$null
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $second) 'Offline restart preserves the installed update'
    Remove-WorkDirectory $root 'previous'
    [IO.Directory]::Move($current,$old)
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $second -and !(Test-Path $old)) 'Interrupted directory exchange recovers the last installation'
    Write-Fixture $source $third '2026-03-01T00:00:00Z'
    [IO.File]::Delete($script:asset)
    New-FixtureZip $source $script:asset
    $zip=[IO.Compression.ZipFile]::Open($script:asset,[IO.Compression.ZipArchiveMode]::Update)
    try { [void]$zip.CreateEntry('../escape.txt') } finally { $zip.Dispose() }
    $script:offer=@{commit=$third; published=[DateTimeOffset]'2026-03-03T00:00:00Z'; size=(Get-Item $script:asset).Length; hash=(Get-FileHash $script:asset).Hash}
    Install-WindowsRelease $root $seed
    Assert (!(Test-Path (Join-Path $root 'escape.txt')) -and (Read-Release $current).commit -eq $second) 'Unsafe ZIP entries cannot escape or become active'
    [IO.File]::Delete($script:asset)
    New-FixtureZip $source $script:asset
    $script:offer.hash=(Get-FileHash $script:asset).Hash
    $script:offer.size=(Get-Item $script:asset).Length
    $script:offer.commit='4'*40
    Install-WindowsRelease $root $seed
    Assert ((Read-Release $current).commit -eq $second) 'Release identity is checked before activation'
    # Staged in-game update flow: download + verify + extract while Windows stays untouched, then atomic apply.
    $statusJson = Join-Path $fixtureRoot 'update-status.json'
    $cancelFlag = Join-Path $fixtureRoot 'update.cancel'
    $script:offer = @{commit=$third; tag="windows-$third"; size=(Get-Item $script:asset).Length; hash='b'*64; private=$false}
    $stageFailed = $false
    try { [void](Stage-WindowsRelease $root $statusJson '' $third) } catch { $stageFailed = $true }
    $st = [IO.File]::ReadAllText($statusJson) | ConvertFrom-Json
    Assert ($stageFailed -and $st.phase -eq 'failed' -and (Read-Release $current).commit -eq $second -and !(Test-Path (Join-Path $root $StagedMarker))) 'Staged SHA-256 failure reports failed status and keeps active installation intact'
    $script:offer.hash = (Get-FileHash $script:asset).Hash
    [IO.File]::WriteAllText($cancelFlag,'1')
    $cancelled = Stage-WindowsRelease $root $statusJson $cancelFlag $third
    $st = [IO.File]::ReadAllText($statusJson) | ConvertFrom-Json
    Assert ($null -eq $cancelled -and $st.phase -eq 'cancelled' -and (Read-Release $current).commit -eq $second) 'Cancelling a staged update cleans incoming files and reports cancelled'
    [IO.File]::Delete($cancelFlag)
    $staged = Stage-WindowsRelease $root $statusJson '' $third
    $st = [IO.File]::ReadAllText($statusJson) | ConvertFrom-Json
    Assert ($null -ne $staged -and $st.phase -eq 'staged' -and $st.percent -eq 100 -and (Read-Release $current).commit -eq $second -and (Read-Release (Join-Path $root 'incoming')).commit -eq $third) 'Staging prepares incoming release with progress status while active game files stay untouched'
    [void](Complete-StagedRelease $root $seed $statusJson)
    $st = [IO.File]::ReadAllText($statusJson) | ConvertFrom-Json
    Assert ($st.phase -eq 'restarting' -and (Read-Release $current).commit -eq $third -and [IO.File]::ReadAllText((Join-Path $current $savedRel)) -eq 'new settings' -and !(Test-Path (Join-Path $root $StagedMarker))) 'Complete-StagedRelease atomically swaps the verified release and preserves Saved data'
    $before = $script:downloads
    [void](Stage-WindowsRelease $root $statusJson '' $third)
    [void](Complete-StagedRelease $root $seed $statusJson)
    Assert ($script:downloads -eq $before -and (Read-Release $current).commit -eq $third) 'Staging when already up to date reuses the verified installation without re-downloading'
    foreach ($bad in '/outside','D:/outside','dir/file:stream','CON.txt','A/COM1.txt','dir/','a//b','a/./b','a/../b','bad\name','Mapwar/Saved/logs') {
        $rejected=$false
        try { [void](Get-PayloadPath $root $bad) } catch { $rejected=$true }
        Assert $rejected "Reject unsafe filename $bad"
    }
    & {
        $props = @{draft=$false;prerelease=$false;tag_name="windows-$second";published_at='2026-02-02T00:00:00Z';
            assets=@(@{name=$ArchiveName;state='uploaded';digest='sha256:'+('4'*64);size=987})}
        $fixtureHttp = ($props | ConvertTo-Json -Depth 3 -Compress)
        function curl.exe { $global:LASTEXITCODE=0; Write-Output $fixtureHttp; Write-Output '200' }
        $meta = & $officialLatest
        Assert ($meta.commit -eq $second -and $meta.hash -eq ('4'*64) -and !$meta.private) 'GitHub latest-release metadata validates tag and official asset digest'
        function curl.exe { $global:LASTEXITCODE=0; Write-Output '{}'; Write-Output '404' }
        function gh.exe { $global:LASTEXITCODE=0; Write-Output $fixtureHttp }
        $meta = & $officialLatest
        Assert ($meta.private -and $meta.commit -eq $second) 'Private release lookup can use the current GitHub CLI login'
    }
    $checkout=(Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
    $package=Join-Path $fixtureRoot 'published/Windows'
    Write-Fixture $package $third '2026-03-01T00:00:00Z'
    foreach ($name in 'Mapwar/Binaries/Win64/mapwar-peer.exe','Mapwar/Binaries/DistrictBuilder/DistrictBuilder.exe',
                     'Mapwar/Binaries/DistrictBuilder/MapwarPrepare.exe','ThirdParty/MapwarPeer-Licenses.zip') {
        $file=Get-PayloadPath $package $name
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file))
        [IO.File]::WriteAllText($file,'fixture')
    }
    [void][IO.Directory]::CreateDirectory((Join-Path $package 'Mapwar/Saved'))
    [IO.File]::WriteAllText((Join-Path $package 'Mapwar/Saved/private.txt'),'fixture')
    & (Join-Path $checkout 'Tools/Build/share_windows.ps1') -WindowsFolder $package -PublishFolder (Split-Path $package) | Out-Null
    $packed=Read-Release $package
    $sha=& git -C $checkout rev-parse HEAD
    Assert ($packed.commit -ceq $sha -and $packed.files -notcontains 'Mapwar/Saved/private.txt') 'Published marker identifies the exact git commit and excludes user data'
    $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path (Split-Path $package) $ArchiveName))
    try {
        Assert ($null -ne $zip.GetEntry('Play-UE.cmd') -and $null -ne $zip.GetEntry('Tools/Update/run_windows.ps1') -and
            $zip.Entries.Count -eq 1+$packed.files.Count -and $null -eq $zip.GetEntry('Mapwar/Saved/private.txt')) 'Published ZIP includes the launcher and manifest plus only listed payload files'
    } finally { $zip.Dispose() }
    foreach ($name in 'Play-UE.cmd','Tools/Update/run_windows.ps1') {
        Assert ((Get-FileHash (Join-Path $package $name)).Hash -eq (Get-FileHash (Join-Path $checkout $name)).Hash) "Shipped launcher matches source $name"
    }
    $fakeLocal = $env:LOCALAPPDATA
    try {
        $env:LOCALAPPDATA = Join-Path $fixtureRoot 'test-account'
        $stub='param([string]$SeedFolder,[string]$District,[switch]$UpdateOnly); Write-Output "launcher $UpdateOnly $SeedFolder $District"'
        [IO.File]::WriteAllText((Join-Path $package 'Tools/Update/run_windows.ps1'),$stub)
        $entry=Join-Path $package 'Play-UE.cmd'
        $result = & $entry -UpdateOnly
        Assert ($LASTEXITCODE -eq 0 -and $result -match 'launcher True') 'Portable UpdateOnly uses the updater without opening a game'
        $map=Join-Path $fixtureRoot 'map with spaces'
        [void][IO.Directory]::CreateDirectory($map)
        [IO.File]::WriteAllText((Join-Path $map 'district.nav'),'fixture')
        $result = & $entry -District $map
        Assert ($LASTEXITCODE -eq 0 -and $result.Contains($map)) 'A map path containing spaces reaches the normal updater entry'
        [IO.File]::WriteAllText((Join-Path $package 'Start-UE.ps1'),'Write-Output ("develop " + ($args -join " "))')
        foreach ($arg in '-Check','-Test','-Package') {
            $result = & $entry $arg
            Assert ($LASTEXITCODE -eq 0 -and $result -eq "develop $arg") "Developer entry preserves $arg"
        }
    } finally { $env:LOCALAPPDATA=$fakeLocal }
} finally {
    $parent=[IO.Path]::GetDirectoryName($fixtureRoot)
    if ($parent -eq [IO.Path]::GetTempPath().TrimEnd('\') -and [IO.Path]::GetFileName($fixtureRoot) -match '^machikado-update-test-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $fixtureRoot -Recurse -Force
    }
}
