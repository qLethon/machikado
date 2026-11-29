param([string]$WindowsFolder)
& (Join-Path $PSScriptRoot 'Build/share_windows.ps1') @PSBoundParameters
