@echo off
setlocal
if "%~1"=="" goto play
if /i "%~1"=="-UpdateOnly" if "%~2"=="" goto play
if /i not "%~1"=="-District" goto develop
if "%~2"=="" goto develop
if not "%~3"=="" goto develop
if not exist "%~f2\district.nav" (
  echo Cannot find district.nav in "%~f2"
  exit /b 1
)
:play
set "mapwarUpdater=%~dp0Tools\Update\run_windows.ps1"
set "mapwarSeed=%~dp0."
if exist "%~dp0Start-UE.ps1" goto checkout
if exist "%LOCALAPPDATA%\MachikadoLauncher\Windows\Tools\Update\run_windows.ps1" set "mapwarUpdater=%LOCALAPPDATA%\MachikadoLauncher\Windows\Tools\Update\run_windows.ps1"
goto launch
:checkout
set "mapwarSeed=%~dp0Build\Pin\Windows"
set "mapwarRelease="
if exist "%~dp0Build\Pin\active-release.txt" for /f "delims=" %%R in ('findstr.exe /r /v "[^0123456789abcdef]" "%~dp0Build\Pin\active-release.txt"') do set "mapwarRelease=%%R"
if defined mapwarRelease if exist "%~dp0Build\Pin\Releases\%mapwarRelease%\Windows\Mapwar.exe" set "mapwarSeed=%~dp0Build\Pin\Releases\%mapwarRelease%\Windows"
:launch
if /i "%~1"=="-UpdateOnly" goto updateonly
if "%~1"=="" (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%mapwarUpdater%" -SeedFolder "%mapwarSeed%"
) else (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%mapwarUpdater%" -SeedFolder "%mapwarSeed%" -District "%~f2"
)
if not errorlevel 1 exit /b 0
if not exist "%~dp0Start-UE.ps1" exit /b 1
goto develop
:updateonly
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%mapwarUpdater%" -SeedFolder "%mapwarSeed%" -UpdateOnly
exit /b %errorlevel%
:develop
if not exist "%~dp0Start-UE.ps1" (
  echo Launch with Play-UE.cmd or Play-UE.cmd -District folder.
  exit /b 1
)
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0Start-UE.ps1" %*
exit /b %errorlevel%
