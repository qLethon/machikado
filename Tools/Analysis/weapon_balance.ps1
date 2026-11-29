param(
    [ValidateSet('All','Balance','Accuracy')]
    [string] $Analysis = 'All',
    [string] $OutputDirectory = (Join-Path $PSScriptRoot '../../Docs/Reference')
)

$ErrorActionPreference = 'Stop'
$headers = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../Source/Mapwar')).Path
$destination = [IO.Path]::GetFullPath($OutputDirectory)
$vswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installation) { throw 'Visual Studio C++ x64 build tools are required.' }
$vsDevCmd = Join-Path $installation 'Common7/Tools/VsDevCmd.bat'
$buildDir = Join-Path ([IO.Path]::GetTempPath()) ('mapwar-weapon-analysis-' + [guid]::NewGuid())
[IO.Directory]::CreateDirectory($buildDir) | Out-Null

try {
    # ASCII command text with paths supplied through Unicode environment variables.
    $compileScript = @'
@call "%MAPWAR_ANALYSIS_VSDEV%" -no_logo -arch=x64 >nul
@if errorlevel 1 exit /b 1
@cl /nologo /O2 /EHsc /utf-8 /std:c++20 /I"%MAPWAR_ANALYSIS_HEADERS%" "%MAPWAR_ANALYSIS_SOURCE%" /Foanalysis.obj /Feanalysis.exe
'@
    [IO.File]::WriteAllText((Join-Path $buildDir 'compile.cmd'),$compileScript,[Text.Encoding]::ASCII)
    $jobs = if ($Analysis -eq 'All') { 'balance','accuracy' } else { $Analysis.ToLowerInvariant() }
    foreach ($name in $jobs) {
        $build = New-Object Diagnostics.ProcessStartInfo
        $build.FileName = $env:COMSPEC
        $build.Arguments = '/d /c compile.cmd'
        $build.WorkingDirectory = $buildDir
        $build.UseShellExecute = $false
        $build.CreateNoWindow = $true
        $build.EnvironmentVariables['MAPWAR_ANALYSIS_VSDEV'] = $vsDevCmd
        $build.EnvironmentVariables['MAPWAR_ANALYSIS_HEADERS'] = $headers
        $build.EnvironmentVariables['MAPWAR_ANALYSIS_SOURCE'] = Join-Path $PSScriptRoot "weapon_$name.cpp"
        $compiler = [Diagnostics.Process]::Start($build)
        try {
            $compiler.WaitForExit()
            if ($compiler.ExitCode -ne 0) { throw "Compilation failed for weapon_$name.cpp." }
        } finally { $compiler.Dispose() }

        $run = New-Object Diagnostics.ProcessStartInfo
        $run.FileName = Join-Path $buildDir 'analysis.exe'
        $run.WorkingDirectory = $buildDir
        $run.UseShellExecute = $false
        $run.CreateNoWindow = $true
        $run.RedirectStandardOutput = $true
        $csv = Join-Path $buildDir "mapwar-weapon-$name.csv"
        $file = [IO.File]::Create($csv)
        try {
            $process = [Diagnostics.Process]::Start($run)
            try {
                $process.StandardOutput.BaseStream.CopyTo($file)
                $process.WaitForExit()
                if ($process.ExitCode -ne 0) { throw "Execution failed for weapon_$name.cpp." }
            } finally { $process.Dispose() }
        } finally { $file.Dispose() }
        [IO.Directory]::CreateDirectory($destination) | Out-Null
        $result = Join-Path $destination ([IO.Path]::GetFileName($csv))
        [IO.File]::Copy($csv,$result,$true)
        Write-Output $result
    }
} finally {
    Get-ChildItem -LiteralPath $buildDir -File | Remove-Item -Force
    [IO.Directory]::Delete($buildDir)
}
