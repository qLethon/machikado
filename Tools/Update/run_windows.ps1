# Windows PowerShell 5.1. The portable launcher and source checkout share one
# per-user installation, so updates keep the same executable/firewall path.
param([string]$SeedFolder, [string]$District, [switch]$UpdateOnly)
$ErrorActionPreference = 'Stop'
$Repository = 'qLethon/machikado'
$ArchiveName = 'Mapwar-Online-Windows.zip'
$Marker = 'machikado-release.json'
$RequiredFiles = @('Mapwar.exe','Mapwar/Binaries/Win64/Mapwar.exe','Mapwar/Content/Paks/Mapwar-Windows.pak',
    'Mapwar/Content/Paks/Mapwar-Windows.ucas','Mapwar/Content/Paks/Mapwar-Windows.utoc','Play-UE.cmd','Tools/Update/run_windows.ps1')

function Get-PayloadPath([string]$Root, [string]$Relative) {
    if (!$Relative -or $Relative -match '[\\:<>"|?*\x00-\x1F]' -or $Relative -match '(^|/)(\.\.?|)(/|$)' -or
        $Relative -match '[. ](/|$)' -or $Relative -match '(^|/)(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\.|/|$)' -or
        $Relative -match '(^|/)Saved(/|$)') { throw "Invalid release path: $Relative" }
    $base = [IO.Path]::GetFullPath($Root).TrimEnd('\') + '\'
    $full = [IO.Path]::GetFullPath([IO.Path]::Combine($base,$Relative))
    if (!$full.StartsWith($base,[StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid release path.' }
    return $full
}

function Read-Release([string]$Folder) {
    if (!$Folder -or ![IO.File]::Exists((Join-Path $Folder $Marker))) { return }
    $info = [IO.File]::ReadAllText((Join-Path $Folder $Marker)) | ConvertFrom-Json
    if ($info.schema -ne 1 -or $info.commit -cnotmatch '^[0-9a-f]{40}$' -or !$info.built_utc -or
        !$info.files -or $info.files.Count -lt $RequiredFiles.Count -or $info.files.Count -gt 50000) { throw 'Invalid release manifest.' }
    [void][DateTimeOffset]::Parse($info.built_utc,[Globalization.CultureInfo]::InvariantCulture)
    foreach ($file in $RequiredFiles) {
        if ($info.files -notcontains $file -or ![IO.File]::Exists((Join-Path $Folder $file))) { throw "Incomplete release: $file" }
    }
    return $info
}

function Get-LatestRelease {
    # PowerShell 5 can promote stderr from a native command to a terminating
    # error before the HTTP status is available. Inspect curl/gh exit codes here.
    $ErrorActionPreference = 'Continue'
    $api = "repos/$Repository/releases/latest"
    $reply = @(& curl.exe --silent --show-error --connect-timeout 3 --max-time 7 --proto '=https' -A 'Machikado-Windows' -w '\n%{http_code}' "https://api.github.com/$api" 2>$null)
    if ($LASTEXITCODE -ne 0 -or !$reply.Count) { throw 'GitHub is offline.' }
    $code = $reply[-1]
    $private = $false
    if ($code -eq '200') { $data = ($reply[0..($reply.Count-2)] -join [Environment]::NewLine) | ConvertFrom-Json }
    elseif ($code -in '403','404' -and (Get-Command gh.exe -ErrorAction SilentlyContinue)) {
        # GitHub CLI uses the current user's credential store for a private repo.
        $text = & gh.exe api $api 2>$null
        if ($LASTEXITCODE) { throw 'No accessible Windows release.' }
        $data = ($text -join [Environment]::NewLine) | ConvertFrom-Json
        $private = $true
    } else { throw "No accessible Windows release (HTTP $code)." }
    if ($data.draft -or $data.prerelease -or $data.tag_name -cnotmatch '^windows-([0-9a-f]{40})$') { throw 'Unexpected release tag.' }
    $revision = $Matches[1]
    $zip = @($data.assets | Where-Object { $_.name -ceq $ArchiveName -and $_.state -eq 'uploaded' })
    if ($zip.Count -ne 1 -or $zip[0].size -le 0) { throw 'Windows ZIP is not available.' }
    $hash = ''
    if ($zip[0].digest -match '^sha256:([0-9a-f]{64})$') { $hash = $Matches[1] }
    elseif (!($data.assets | Where-Object { $_.name -ceq "$ArchiveName.sha256" -and $_.state -eq 'uploaded' -and $_.size -le 1024 })) {
        throw 'The release has no SHA-256 checksum.'
    }
    return @{ commit=$revision; tag=$data.tag_name;
              size=[long]$zip[0].size; hash=$hash; private=$private }
}

function Save-Asset($Release, [string]$Name, [string]$Destination) {
    if ([IO.File]::Exists($Destination)) { [IO.File]::Delete($Destination) }
    if ($Release.private) {
        & gh.exe release download $Release.tag --repo $Repository --pattern $Name --output $Destination
    } else {
        $url = "https://github.com/$Repository/releases/download/$($Release.tag)/$Name"
        $progress = if ($Name -eq $ArchiveName -and ![Console]::IsErrorRedirected) { '--progress-bar' } else { '--silent' }
        & curl.exe --fail --location $progress --show-error --connect-timeout 10 --speed-time 45 --speed-limit 1024 --retry 1 --proto '=https' --proto-redir '=https' --output $Destination $url
    }
    if ($LASTEXITCODE) { throw "Could not download $Name." }
}

function Expand-Release($Release,[string]$Root,[string]$Incoming) {
    $archive = Join-Path $Root 'update.zip'
    $checksum = Join-Path $Root 'checksum.txt'
    try {
        $hash = $Release.hash
        if (!$hash) {
            Save-Asset $Release "$ArchiveName.sha256" $checksum
            $sidecar = [IO.File]::ReadAllText($checksum).Trim()
            if ($sidecar -notmatch ('^([0-9a-f]{64})(?:\s+\*?'+[regex]::Escape($ArchiveName)+')?$')) { throw 'Invalid SHA-256 checksum.' }
            $hash = $Matches[1]
        }
        Write-Host ('Downloading Windows update ({0:N0} MB)...' -f ($Release.size/1MB))
        Save-Asset $Release $ArchiveName $archive
        if ((Get-Item -LiteralPath $archive).Length -ne $Release.size -or (Get-FileHash -LiteralPath $archive).Hash -ne $hash) {
            throw 'The Windows ZIP did not pass SHA-256 verification.'
        }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead($archive)
        try {
            foreach ($entry in $zip.Entries) {
                $target = Get-PayloadPath $Incoming $entry.FullName
                [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$target,$false)
            }
        } finally { $zip.Dispose() }
        $info = Read-Release $Incoming
        if (!$info -or $info.commit -cne $Release.commit) { throw 'The downloaded game does not match the advertised commit.' }
        foreach ($file in $info.files) {
            if (![IO.File]::Exists((Get-PayloadPath $Incoming $file))) { throw "Missing release file: $file" }
        }
    } finally {
        if ([IO.File]::Exists($archive)) { [IO.File]::Delete($archive) }
        if ([IO.File]::Exists($checksum)) { [IO.File]::Delete($checksum) }
    }
}

function Copy-Seed([string]$Source,$Info,[string]$Incoming) {
    Write-Host 'Installing the bundled Windows game...'
    foreach ($file in @($Info.files) + $Marker) {
        $target = Get-PayloadPath $Incoming $file
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        [IO.File]::Copy((Get-PayloadPath $Source $file),$target)
    }
}

function Copy-InitialSaved([string]$Source,[string]$Destination) {
    if (![IO.Directory]::Exists($Source) -or ([IO.File]::GetAttributes($Source) -band [IO.FileAttributes]::ReparsePoint)) { return }
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
    foreach ($item in [IO.DirectoryInfo]::new($Source).EnumerateFileSystemInfos()) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
        $dest = Join-Path $Destination $item.Name
        if ($item -is [IO.DirectoryInfo]) { Copy-InitialSaved $item.FullName $dest }
        else { [IO.File]::Copy($item.FullName,$dest) }
    }
}

function Assert-PlainDirectory([string]$Path) {
    if ([IO.Directory]::Exists($Path) -and ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected directory link: $Path"
    }
}

function Remove-WorkDirectory([string]$Root,[string]$Leaf) {
    if ($Leaf -cnotin 'incoming','previous') { throw 'Unexpected update workspace.' }
    $folder = [IO.Path]::GetFullPath((Join-Path $Root $Leaf))
    if ([IO.Path]::GetDirectoryName($folder) -ne [IO.Path]::GetFullPath($Root)) { throw 'Invalid update workspace.' }
    if (![IO.Directory]::Exists($folder)) { return }
    # Never follow a directory junction on recursive cleanup.
    $todo = [Collections.Generic.Stack[string]]::new()
    $todo.Push($folder)
    while ($todo.Count) {
        $dir = $todo.Pop()
        Assert-PlainDirectory $dir
        foreach ($child in [IO.Directory]::EnumerateDirectories($dir)) { $todo.Push($child) }
    }
    [IO.Directory]::Delete($folder,$true)
}

function Restore-Installation([string]$Root) {
    $current = Join-Path $Root 'Windows'
    $old = Join-Path $Root 'previous'
    foreach ($p in $Root,$current,$old,(Join-Path $Root 'incoming')) { Assert-PlainDirectory $p }
    if (![IO.Directory]::Exists($current) -and [IO.Directory]::Exists($old)) { [IO.Directory]::Move($old,$current) }
    $saved = Join-Path $old 'Mapwar/Saved'
    if ([IO.Directory]::Exists($saved)) {
        $dest = Join-Path $current 'Mapwar/Saved'
        if ([IO.Directory]::Exists($dest)) { throw 'Two sets of local Saved files need to be preserved.' }
        [IO.Directory]::Move($saved,$dest)
    }
}

function Install-WindowsRelease([string]$Root,[string]$Seed,[switch]$RequireUpdate) {
    $current = Join-Path $Root 'Windows'
    $previous = Join-Path $Root 'previous'
    $incoming = Join-Path $Root 'incoming'
    Restore-Installation $Root
    $installed = Read-Release $current
    if (!$installed -and [IO.Directory]::Exists($current)) { throw 'Existing destination is not a managed release.' }
    $source = Read-Release $Seed
    $useSeed = $source -and (!$installed -or ($source.commit -ne $installed.commit -and
        [DateTimeOffset]::Parse($source.built_utc) -gt [DateTimeOffset]::Parse($installed.built_utc)))
    try { $latest = Get-LatestRelease } catch { Write-Warning $_.Exception.Message; $latest = $null }
    $needDownload = $false
    if ($latest) {
        # GitHub's chosen latest release is authoritative even after a rollback,
        # or when a player's PC and the build host have different clocks.
        if ($installed -and $installed.commit -ceq $latest.commit) { return }
        $useSeed = $source -and $source.commit -ceq $latest.commit
        $needDownload = !$useSeed
    }
    if (!$needDownload -and !$useSeed) { return }
    Remove-WorkDirectory $Root 'incoming'
    [IO.Directory]::CreateDirectory($incoming) | Out-Null
    if ($needDownload) {
        try { Expand-Release $latest $Root $incoming }
        catch {
            Write-Warning $_.Exception.Message
            Remove-WorkDirectory $Root 'incoming'
            if ($RequireUpdate) { throw }
            if ($installed -or !$source) { return }
            [IO.Directory]::CreateDirectory($incoming) | Out-Null
            Copy-Seed $Seed $source $incoming
        }
    } else { Copy-Seed $Seed $source $incoming }
    if (!$installed -and $Seed) { Copy-InitialSaved (Join-Path $Seed 'Mapwar/Saved') (Join-Path $incoming 'Mapwar/Saved') }
    Remove-WorkDirectory $Root 'previous'
    if ($installed) { [IO.Directory]::Move($current,$previous) }
    try {
        [IO.Directory]::Move($incoming,$current)
        Restore-Installation $Root
    } catch {
        Restore-Installation $Root
        throw
    }
}

function Start-Machikado([string]$Seed,[string]$DistrictPath,[switch]$UpdateOnly) {
    $root = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'MachikadoLauncher'
    $current = Join-Path $root 'Windows'
    Assert-PlainDirectory $root
    [IO.Directory]::CreateDirectory($root) | Out-Null
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $lock = $null
    while (!$lock) {
        try { $lock = [IO.File]::Open((Join-Path $root 'update.lock'),'OpenOrCreate','ReadWrite','None') }
        catch [IO.IOException] {
            if ($timer.Elapsed.TotalMinutes -gt 30) { throw 'Another launcher is still applying an update.' }
            Start-Sleep -Milliseconds 300
        }
    }
    try {
        $running = @(Get-Process -Name Mapwar -ErrorAction SilentlyContinue | Where-Object {
            $_.Path -and $_.Path.StartsWith($current+'\',[StringComparison]::OrdinalIgnoreCase)
        })
        if ($running.Count) {
            if ($UpdateOnly) { throw 'Close the installed game to apply a Windows update.' }
            Write-Host 'Machikado is already running.'
            return
        }
        try { Install-WindowsRelease $root $Seed -RequireUpdate:$UpdateOnly }
        catch { if ($UpdateOnly) { throw }; Write-Warning $_.Exception.Message }
        if ($UpdateOnly) {
            $installed = Read-Release $current
            if (!$installed) { throw 'No verified Windows installation is available.' }
            Write-Host "Installed $($installed.commit) in $current"
            return
        }
        $game = Join-Path $current 'Mapwar.exe'
        if (![IO.File]::Exists($game) -and $Seed) { $game = Join-Path $Seed 'Mapwar.exe' }
        if (![IO.File]::Exists($game)) { throw 'No installed game. Connect to GitHub or extract the complete Windows release.' }
        $options = @{FilePath=$game; WorkingDirectory=[IO.Path]::GetDirectoryName($game)}
        if ($DistrictPath) {
            $map = (Resolve-Path -LiteralPath $DistrictPath).Path
            if (![IO.File]::Exists((Join-Path $map 'district.nav'))) { throw 'The selected folder has no district.nav.' }
            $options.ArgumentList = '-MapwarDistrict="' + $map.TrimEnd('\') + '"'
        }
        Start-Process @options
    } finally { $lock.Dispose() }
}

if ($MyInvocation.InvocationName -ne '.') { Start-Machikado $SeedFolder $District -UpdateOnly:$UpdateOnly }
