$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
$toolchain = Join-Path $env:LOCALAPPDATA 'MapwarBuild/Rust'
$cargo = Get-Command cargo.exe -ErrorAction SilentlyContinue
if (!$cargo) {
    $env:CARGO_HOME = Join-Path $toolchain 'cargo'
    $env:RUSTUP_HOME = Join-Path $toolchain 'toolchains'
    $env:PATH = "$env:CARGO_HOME\bin;$env:PATH"
    $cargo = Get-Command cargo.exe
}
$env:CARGO_TARGET_DIR = Join-Path $toolchain 'target'
# Panic locations and Cargo dependency paths are compiled into release binaries.
# Use individual arguments so a checkout or profile containing spaces is remapped too.
$flags = @()
if ($env:CARGO_ENCODED_RUSTFLAGS) { $flags += $env:CARGO_ENCODED_RUSTFLAGS.Split([char]31) }
elseif ($env:RUSTFLAGS) { $flags += @($env:RUSTFLAGS -split '\s+' | Where-Object { $_ }) }
foreach ($path in @($env:USERPROFILE,$env:CARGO_HOME,$env:RUSTUP_HOME,$root) | Where-Object { $_ } | Select-Object -Unique) {
    $flags += "--remap-path-prefix=$path=/mapwar-build"
}
$env:CARGO_ENCODED_RUSTFLAGS = $flags -join [char]31
& $cargo.Source build --locked --release --manifest-path (Join-Path $root 'Online/Cargo.toml')
if ($LASTEXITCODE) { throw "Peer transport build failed ($LASTEXITCODE)" }
$dest = Join-Path $root 'Source/ThirdParty/MapwarPeer/Win64'
New-Item -Path $dest -ItemType Directory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $env:CARGO_TARGET_DIR 'release/mapwar-peer.exe') -Destination $dest -Force
