param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference = 'Stop'

function Get-EngineWorkspace([string]$path) {
    if ($path -notmatch '[^\x00-\x7f]') { return $path }
    $digest = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($path))
    $key = [BitConverter]::ToString($digest).Replace('-','').Substring(0,12)
    return Join-Path $env:LOCALAPPDATA "MapwarBuild\Workspace-$key"
}

$checkout = (Get-Item -LiteralPath $Root).FullName
$primary = $checkout
# Linked worktrees have their own source and compiler intermediates. Stage
# their games at the primary checkout's usual path so Windows sees one app.
$gitFile = Join-Path $checkout '.git'
if ([IO.File]::Exists($gitFile) -and [IO.File]::ReadAllText($gitFile).Trim() -match '^gitdir: (.+)$') {
    $gitDir = [IO.Path]::GetFullPath([IO.Path]::Combine($checkout,$Matches[1]))
    $commonFile = Join-Path $gitDir 'commondir'
    if ([IO.File]::Exists($commonFile)) {
        $common = [IO.Path]::GetFullPath([IO.Path]::Combine($gitDir,[IO.File]::ReadAllText($commonFile).Trim()))
        if ([IO.Path]::GetFileName($common) -eq '.git') { $primary = [IO.Path]::GetDirectoryName($common) }
    }
}
# A release builder has a separate checkout of GitHub main. Use the installed
# workstation's stage and mutex so its executable keeps the same firewall path.
if ($env:MAPWAR_STAGE_OWNER) {
    $owner = Get-Item -LiteralPath $env:MAPWAR_STAGE_OWNER -ErrorAction Stop
    if (!(Test-Path -LiteralPath (Join-Path $owner.FullName 'Mapwar.uproject') -PathType Leaf)) {
        throw 'MAPWAR_STAGE_OWNER must point to the existing Mapwar project.'
    }
    $primary = $owner.FullName
}
$lockHash = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($primary.ToUpperInvariant()))
[pscustomobject]@{
    Project = Get-EngineWorkspace $checkout
    Stage = Join-Path (Get-EngineWorkspace $primary) 'Saved\StagedBuilds'
    Mutex = 'Local\MapwarPublish-' + [BitConverter]::ToString($lockHash,0,8)
}
