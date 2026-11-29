param(
    [Parameter(Mandatory)][string]$ReportDirectory,
    [string[]]$RequiredTests,
    [string]$Suite,
    [Parameter(Mandatory)][string]$Log
)
$ErrorActionPreference = 'Stop'
$index = Join-Path $ReportDirectory 'index.json'
if (!(Test-Path -LiteralPath $index)) { throw "Game produced no automation report. See $Log" }
$tests = (Get-Content -LiteralPath $index -Raw -Encoding UTF8 | ConvertFrom-Json).tests
if (!$tests) { throw "Automation report contains no tests for $Suite. See $Log" }
foreach ($required in $RequiredTests) {
    if ($tests.fullTestPath -notcontains $required) { throw "Missing test $required. See $Log" }
}
foreach ($test in $tests) {
    if ($Suite -and $test.fullTestPath -ne $Suite -and $test.fullTestPath -notlike "$Suite.*") {
        throw "Unexpected test $($test.fullTestPath) in $Suite. See $index"
    }
    Write-Host "$($test.fullTestPath) - $($test.state)"
    if ($test.state -ne 'Success' -or $test.errors -gt 0) { throw "Automation test failed. See $index" }
}
