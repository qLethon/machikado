param([switch]$RelayOnly, [string]$WindowsFolder, [string]$District)
# The original command tests the distributed build by default.
if (!$WindowsFolder) { $PSBoundParameters['WindowsFolder'] = Join-Path (Split-Path $PSScriptRoot) 'Build/Pin/Windows' }
& (Join-Path $PSScriptRoot 'Test/test_room.ps1') @PSBoundParameters
