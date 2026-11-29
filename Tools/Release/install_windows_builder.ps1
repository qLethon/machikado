param([switch]$Uninstall)
$ErrorActionPreference = 'Stop'
$taskName = 'Machikado Windows Releases'
$state = Join-Path $env:LOCALAPPDATA 'MachikadoRelease'
$worker = Join-Path $state 'windows_builder.py'
$stageOwner = (Get-Item -LiteralPath (Join-Path $PSScriptRoot '../..')).FullName
$startup = Join-Path ([Environment]::GetFolderPath('Startup')) 'Machikado Windows Releases.lnk'
if ($Uninstall) {
    $task = Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
    if ($task) { Stop-ScheduledTask -TaskName $taskName; Unregister-ScheduledTask -TaskName $taskName -Confirm:$false }
    if (Test-Path -LiteralPath $startup) { Remove-Item -LiteralPath $startup }
    if (Test-Path -LiteralPath (Join-Path $state 'watch.enabled')) { Remove-Item -LiteralPath (Join-Path $state 'watch.enabled') }
    return
}

$python = (& py -3 -c 'import sys; assert sys.version_info >= (3,11); print(sys.executable)').Trim()
if ($LASTEXITCODE) { throw 'Python 3.11 or later is required.' }
$pythonw = Join-Path (Split-Path $python) 'pythonw.exe'
if (!(Test-Path -LiteralPath $pythonw -PathType Leaf)) { throw 'pythonw.exe is required for the background builder.' }
foreach ($program in 'git.exe','gh.exe','uv.exe') { $null = Get-Command $program }
$push = & gh api repos/qLethon/machikado --jq '.permissions.push'
if ($LASTEXITCODE -or $push -ne 'true') { throw 'Sign in to GitHub CLI with permission to publish this repository.' }
New-Item -Path $state -ItemType Directory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'windows_builder.py') -Destination "$worker.new" -Force
if ([IO.File]::Exists($worker)) { [IO.File]::Replace("$worker.new",$worker,[System.Management.Automation.Language.NullString]::Value) }
else { [IO.File]::Move("$worker.new",$worker) }
$argsLine = '"{0}" --stage-owner "{1}"' -f $worker,$stageOwner
$marker = Join-Path $state 'watch.enabled'
try {
    $action = New-ScheduledTaskAction -Execute $pythonw -Argument $argsLine -WorkingDirectory $state
    $trigger = New-ScheduledTaskTrigger -Once -At ((Get-Date).AddMinutes(1)) -RepetitionInterval (New-TimeSpan -Minutes 5)
    $principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive -RunLevel Limited
    $settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -MultipleInstances IgnoreNew -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Hours 6)
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Settings $settings -Principal $principal -Force | Out-Null
} catch {
    # Some Windows editions/policies disallow task registration by a standard
    # user. Start at user logon and poll at the same interval in that case.
    if ($_.Exception.HResult -ne -2147024891 -and $_.FullyQualifiedErrorId -notmatch '0x80070005|UnauthorizedAccess') { throw }
    $argsLine += ' --watch'
    $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($startup)
    $shortcut.TargetPath = $pythonw
    $shortcut.Arguments = $argsLine
    $shortcut.WorkingDirectory = $state
    $shortcut.Save()
    [IO.File]::WriteAllText($marker,'enabled')
    Start-Process -FilePath $pythonw -ArgumentList $argsLine -WorkingDirectory $state -WindowStyle Hidden
    Write-Host "Installed the current-user Startup builder. Local logs: $state"
    return
}
if (Test-Path -LiteralPath $startup) { Remove-Item -LiteralPath $startup }
if (Test-Path -LiteralPath $marker) { Remove-Item -LiteralPath $marker }
Write-Host "Installed scheduled task '$taskName'. Local logs: $state"
