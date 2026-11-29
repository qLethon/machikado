param([string]$ProfileFolder, [ValidateSet('runner','lumen','nox')][string]$Character)
$ErrorActionPreference = 'Stop'
$config = New-Item -ItemType Directory -Force -Path (Join-Path $ProfileFolder 'Saved/Config')
[IO.File]::WriteAllText((Join-Path $config.FullName 'Character.txt'), $Character)
Write-Host "Benchmark character: $Character ($ProfileFolder)"
