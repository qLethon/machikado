# Windows PowerShell 5.1. The portable launcher and source checkout share one
# per-user installation, so updates keep the same executable/firewall path.
param(
    [string]$SeedFolder,
    [string]$District,
    [switch]$UpdateOnly,
    [switch]$StageOnly,
    [switch]$ApplyStaged,
    [int]$WaitForPid = 0,
    [switch]$Restart,
    [string]$StatusFile,
    [string]$CancelFile,
    [string]$ExpectedCommit
)
$ErrorActionPreference = 'Stop'
$Repository = 'qLethon/machikado'
$ArchiveName = 'Mapwar-Online-Windows.zip'
$Marker = 'machikado-release.json'
$StagedMarker = 'staged-release.json'
$RequiredFiles = @('Mapwar.exe','Mapwar/Binaries/Win64/Mapwar.exe','Mapwar/Content/Paks/Mapwar-Windows.pak',
    'Mapwar/Content/Paks/Mapwar-Windows.ucas','Mapwar/Content/Paks/Mapwar-Windows.utoc','Play-UE.cmd','Tools/Update/run_windows.ps1')

function Write-UpdateStatus([string]$Path,[string]$Phase,[int]$Percent,[long]$Downloaded,[long]$Total,[string]$Commit='',[string]$Tag='',[string]$Message='') {
    if (!$Path) { return }
    $parent = [IO.Path]::GetDirectoryName($Path)
    if ($parent) { [IO.Directory]::CreateDirectory($parent) | Out-Null }
    $payload = [ordered]@{
        phase = $Phase
        percent = [Math]::Max(0,[Math]::Min(100,$Percent))
        downloaded = [Math]::Max([long]0,$Downloaded)
        total = [Math]::Max([long]0,$Total)
        commit = $Commit
        tag = $Tag
        message = $Message
    } | ConvertTo-Json -Compress
    $temp = "$Path.$([guid]::NewGuid().ToString('N')).tmp"
    [IO.File]::WriteAllText($temp,$payload,[Text.UTF8Encoding]::new($false))
    for ($attempt = 0; $attempt -lt 10; $attempt++) {
        try {
            if ([IO.File]::Exists($Path)) { [IO.File]::Replace($temp,$Path,[System.Management.Automation.Language.NullString]::Value) }
            else { [IO.File]::Move($temp,$Path) }
            return
        } catch [IO.IOException] {
            Start-Sleep -Milliseconds 30
        }
    }
    if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
}

function Test-UpdateCancelled([string]$CancelPath) {
    return [bool]($CancelPath -and [IO.File]::Exists($CancelPath))
}

function Remove-StagedMarker([string]$Root) {
    $file = Join-Path $Root $StagedMarker
    if ([IO.File]::Exists($file)) { [IO.File]::Delete($file) }
}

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

function Format-ProcessArg([string]$Value) {
    if ($Value -match '[\s"]') { return '"' + ($Value -replace '(\\*)"','$1$1\"') + '"' }
    return $Value
}

function Save-Asset($Release, [string]$Name, [string]$Destination, [string]$StatusPath = '', [string]$CancelPath = '') {
    if ([IO.File]::Exists($Destination)) { [IO.File]::Delete($Destination) }
    $trackProgress = [bool](($StatusPath -or $CancelPath) -and $Name -eq $ArchiveName)
    if ($trackProgress) {
        if ($Release.private) {
            $exe = 'gh.exe'
            $procArgs = @('release','download',$Release.tag,'--repo',$Repository,'--pattern',$Name,'--output',$Destination)
        } else {
            $exe = 'curl.exe'
            $url = "https://github.com/$Repository/releases/download/$($Release.tag)/$Name"
            $procArgs = @('--fail','--location','--silent','--show-error','--connect-timeout','10','--speed-time','45',
                '--speed-limit','1024','--retry','1','--proto','=https','--proto-redir','=https','--output',$Destination,$url)
        }
        $argLine = ($procArgs | ForEach-Object { Format-ProcessArg $_ }) -join ' '
        $proc = Start-Process -FilePath $exe -ArgumentList $argLine -WindowStyle Hidden -PassThru
        try {
            $total = [long]$Release.size
            Write-UpdateStatus $StatusPath 'downloading' 0 0 $total $Release.commit $Release.tag ''
            while (!$proc.HasExited) {
                if (Test-UpdateCancelled $CancelPath) {
                    try { $proc.Kill() } catch { }
                    try { $proc.WaitForExit(3000) | Out-Null } catch { }
                    if ([IO.File]::Exists($Destination)) { [IO.File]::Delete($Destination) }
                    throw 'Update cancelled.'
                }
                $bytes = [long]0
                if ([IO.File]::Exists($Destination)) {
                    try { $bytes = [IO.FileInfo]::new($Destination).Length } catch { }
                }
                $pct = if ($total -gt 0) { [Math]::Min(99,[int][Math]::Floor($bytes * 100.0 / $total)) } else { 0 }
                Write-UpdateStatus $StatusPath 'downloading' $pct $bytes $total $Release.commit $Release.tag ''
                Start-Sleep -Milliseconds 200
            }
            $proc.WaitForExit()
            if (Test-UpdateCancelled $CancelPath) {
                if ([IO.File]::Exists($Destination)) { [IO.File]::Delete($Destination) }
                throw 'Update cancelled.'
            }
            if ($proc.ExitCode -ne 0) { throw "Could not download $Name." }
            $finalBytes = if ([IO.File]::Exists($Destination)) { [IO.FileInfo]::new($Destination).Length } else { $total }
            Write-UpdateStatus $StatusPath 'downloading' 100 $finalBytes $total $Release.commit $Release.tag ''
        } finally {
            $proc.Dispose()
        }
        return
    }
    if ($Release.private) {
        & gh.exe release download $Release.tag --repo $Repository --pattern $Name --output $Destination
    } else {
        $url = "https://github.com/$Repository/releases/download/$($Release.tag)/$Name"
        $progress = if ($Name -eq $ArchiveName -and ![Console]::IsErrorRedirected) { '--progress-bar' } else { '--silent' }
        & curl.exe --fail --location $progress --show-error --connect-timeout 10 --speed-time 45 --speed-limit 1024 --retry 1 --proto '=https' --proto-redir '=https' --output $Destination $url
    }
    if ($LASTEXITCODE) { throw "Could not download $Name." }
}

function Expand-Release($Release,[string]$Root,[string]$Incoming,[string]$StatusPath = '',[string]$CancelPath = '') {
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
        if (Test-UpdateCancelled $CancelPath) { throw 'Update cancelled.' }
        Write-Host ('Downloading Windows update ({0:N0} MB)...' -f ($Release.size/1MB))
        if ($StatusPath -or $CancelPath) {
            Save-Asset $Release $ArchiveName $archive $StatusPath $CancelPath
        } else {
            Save-Asset $Release $ArchiveName $archive
        }
        if (Test-UpdateCancelled $CancelPath) { throw 'Update cancelled.' }
        Write-UpdateStatus $StatusPath 'verifying' 0 $Release.size $Release.size $Release.commit $Release.tag ''
        if ((Get-Item -LiteralPath $archive).Length -ne $Release.size -or (Get-FileHash -LiteralPath $archive).Hash -ne $hash) {
            throw 'The Windows ZIP did not pass SHA-256 verification.'
        }
        Write-UpdateStatus $StatusPath 'verifying' 100 $Release.size $Release.size $Release.commit $Release.tag ''
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead($archive)
        try {
            $entryTotal = [Math]::Max(1,$zip.Entries.Count)
            $entryIndex = 0
            Write-UpdateStatus $StatusPath 'extracting' 0 $Release.size $Release.size $Release.commit $Release.tag ''
            foreach ($entry in $zip.Entries) {
                if (Test-UpdateCancelled $CancelPath) { throw 'Update cancelled.' }
                $target = Get-PayloadPath $Incoming $entry.FullName
                [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$target,$false)
                $entryIndex++
                if ($StatusPath -and ($entryIndex -eq $entryTotal -or ($entryIndex % 25) -eq 0)) {
                    $pct = [int][Math]::Floor($entryIndex * 100.0 / $entryTotal)
                    Write-UpdateStatus $StatusPath 'extracting' $pct $Release.size $Release.size $Release.commit $Release.tag ''
                }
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

function Move-DirectoryWithRetry([string]$Source,[string]$Destination) {
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    while ($true) {
        try {
            [IO.Directory]::Move($Source,$Destination)
            return
        } catch [IO.IOException] {
            if ([DateTime]::UtcNow -ge $deadline) { throw }
            Start-Sleep -Milliseconds 250
        } catch [UnauthorizedAccessException] {
            if ([DateTime]::UtcNow -ge $deadline) { throw }
            Start-Sleep -Milliseconds 250
        }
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
    Remove-StagedMarker $Root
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
    if ($installed) { Move-DirectoryWithRetry $current $previous }
    try {
        Move-DirectoryWithRetry $incoming $current
        Restore-Installation $Root
    } catch {
        Restore-Installation $Root
        throw
    }
}

function Stage-WindowsRelease([string]$Root,[string]$StatusPath = '',[string]$CancelPath = '',[string]$Expected = '') {
    $current = Join-Path $Root 'Windows'
    $incoming = Join-Path $Root 'incoming'
    Assert-PlainDirectory $Root
    Assert-PlainDirectory $incoming
    if ($Expected -and $Expected -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid expected commit.' }
    try {
        Write-UpdateStatus $StatusPath 'checking' 0 0 0 '' '' ''
        $latest = Get-LatestRelease
        if ($Expected -and $latest.commit -cne $Expected) {
            throw 'The latest release changed on GitHub. Check for updates again.'
        }
        $installed = Read-Release $current
        if ($installed -and $installed.commit -ceq $latest.commit) {
            Remove-StagedMarker $Root
            $receipt = [ordered]@{
                schema = 1
                commit = $latest.commit
                tag = $latest.tag
                staged_utc = [DateTime]::UtcNow.ToString('o')
                already_installed = $true
            }
            [IO.File]::WriteAllText((Join-Path $Root $StagedMarker),($receipt | ConvertTo-Json -Compress),[Text.UTF8Encoding]::new($false))
            Write-UpdateStatus $StatusPath 'staged' 100 $latest.size $latest.size $latest.commit $latest.tag ''
            return $latest
        }
        Remove-StagedMarker $Root
        Remove-WorkDirectory $Root 'incoming'
        [IO.Directory]::CreateDirectory($incoming) | Out-Null
        Expand-Release $latest $Root $incoming $StatusPath $CancelPath
        $receipt = [ordered]@{
            schema = 1
            commit = $latest.commit
            tag = $latest.tag
            staged_utc = [DateTime]::UtcNow.ToString('o')
            already_installed = $false
        }
        [IO.File]::WriteAllText((Join-Path $Root $StagedMarker),($receipt | ConvertTo-Json -Compress),[Text.UTF8Encoding]::new($false))
        Write-UpdateStatus $StatusPath 'staged' 100 $latest.size $latest.size $latest.commit $latest.tag ''
        return $latest
    } catch {
        $err = $_.Exception.Message
        Remove-StagedMarker $Root
        try { Remove-WorkDirectory $Root 'incoming' } catch { }
        if ($err -eq 'Update cancelled.' -or (Test-UpdateCancelled $CancelPath)) {
            Write-UpdateStatus $StatusPath 'cancelled' 0 0 0 '' '' ''
            return $null
        }
        Write-UpdateStatus $StatusPath 'failed' 0 0 0 '' '' $err
        throw
    }
}

function Wait-ForGameExit([string]$CurrentFolder,[int]$PidToWait = 0,[int]$TimeoutSeconds = 45) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ($true) {
        $alive = $false
        if ($PidToWait -gt 0) {
            try {
                $p = Get-Process -Id $PidToWait -ErrorAction Stop
                if (!$p.HasExited) { $alive = $true }
            } catch { }
        }
        if (!$alive -and $CurrentFolder) {
            $running = @(Get-Process -Name Mapwar -ErrorAction SilentlyContinue | Where-Object {
                $_.Path -and $_.Path.StartsWith($CurrentFolder+'\',[StringComparison]::OrdinalIgnoreCase)
            })
            if ($running.Count -gt 0) { $alive = $true }
        }
        if (!$alive) { return }
        if ([DateTime]::UtcNow -ge $deadline) {
            throw 'Timed out waiting for Mapwar to close before applying the update.'
        }
        Start-Sleep -Milliseconds 200
    }
}

function Complete-StagedRelease([string]$Root,[string]$Seed = '',[string]$StatusPath = '') {
    $current = Join-Path $Root 'Windows'
    $previous = Join-Path $Root 'previous'
    $incoming = Join-Path $Root 'incoming'
    $markerFile = Join-Path $Root $StagedMarker
    Restore-Installation $Root
    if (![IO.File]::Exists($markerFile)) { throw 'No staged Windows update is ready.' }
    $receipt = [IO.File]::ReadAllText($markerFile) | ConvertFrom-Json
    if ($receipt.schema -ne 1 -or $receipt.commit -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid staged release receipt.' }
    try {
        if ($receipt.already_installed) {
            $installed = Read-Release $current
            if (!$installed -or $installed.commit -cne $receipt.commit) { throw 'Installed release no longer matches the staged commit.' }
            Remove-StagedMarker $Root
            Write-UpdateStatus $StatusPath 'restarting' 100 0 0 $receipt.commit ([string]$receipt.tag) ''
            return $current
        }
        $info = Read-Release $incoming
        if (!$info -or $info.commit -cne $receipt.commit) { throw 'Staged Windows release is incomplete or mismatched.' }
        foreach ($file in $info.files) {
            if (![IO.File]::Exists((Get-PayloadPath $incoming $file))) { throw "Missing release file: $file" }
        }
        $installed = Read-Release $current
        if (!$installed -and [IO.Directory]::Exists($current)) { throw 'Existing destination is not a managed release.' }
        if (!$installed -and $Seed) { Copy-InitialSaved (Join-Path $Seed 'Mapwar/Saved') (Join-Path $incoming 'Mapwar/Saved') }
        Write-UpdateStatus $StatusPath 'applying' 100 0 0 $receipt.commit ([string]$receipt.tag) ''
        Remove-WorkDirectory $Root 'previous'
        if ($installed) { Move-DirectoryWithRetry $current $previous }
        try {
            Move-DirectoryWithRetry $incoming $current
            Restore-Installation $Root
        } catch {
            Restore-Installation $Root
            throw
        }
        $verified = Read-Release $current
        if (!$verified -or $verified.commit -cne $receipt.commit) { throw 'Installed release failed post-swap verification.' }
        Remove-StagedMarker $Root
        Write-UpdateStatus $StatusPath 'restarting' 100 0 0 $receipt.commit ([string]$receipt.tag) ''
        return $current
    } catch {
        Write-UpdateStatus $StatusPath 'failed' 0 0 0 $receipt.commit ([string]$receipt.tag) $_.Exception.Message
        throw
    }
}

function Start-Machikado(
    [string]$Seed,
    [string]$DistrictPath,
    [switch]$UpdateOnly,
    [switch]$StageOnly,
    [switch]$ApplyStaged,
    [int]$WaitForPid = 0,
    [switch]$Restart,
    [string]$StatusFile = '',
    [string]$CancelFile = '',
    [string]$ExpectedCommit = ''
) {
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
        if ($StageOnly) {
            $staged = Stage-WindowsRelease $root $StatusFile $CancelFile $ExpectedCommit
            if ($staged) { Write-Host "Staged $($staged.commit) in $root" }
            return
        }
        if ($ApplyStaged) {
            Wait-ForGameExit $current $WaitForPid 45
            [void](Complete-StagedRelease $root $Seed $StatusFile)
            if ($Restart) {
                $game = Join-Path $current 'Mapwar.exe'
                if (![IO.File]::Exists($game)) { throw 'Updated Mapwar.exe was not found.' }
                $options = @{FilePath=$game; WorkingDirectory=[IO.Path]::GetDirectoryName($game)}
                if ($DistrictPath) {
                    $map = (Resolve-Path -LiteralPath $DistrictPath).Path
                    if (![IO.File]::Exists((Join-Path $map 'district.nav'))) { throw 'The selected folder has no district.nav.' }
                    $options.ArgumentList = '-MapwarDistrict="' + $map.TrimEnd('\') + '"'
                }
                Start-Process @options
            }
            return
        }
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

if ($MyInvocation.InvocationName -ne '.') {
    Start-Machikado $SeedFolder $District -UpdateOnly:$UpdateOnly -StageOnly:$StageOnly -ApplyStaged:$ApplyStaged -WaitForPid $WaitForPid -Restart:$Restart -StatusFile $StatusFile -CancelFile $CancelFile -ExpectedCommit $ExpectedCommit
}
