@echo off
rem Aerondel - package a Win64 Development build (cook + stage + pak) for a weak laptop GPU/CPU.
rem Usage: double-click, or run from any folder:  Tools\package_win64.bat
rem Low-disk mode (skip Zen DDC disk writes):     Tools\package_win64.bat -noddc   (or set AERONDEL_NO_DDC=1)
rem Optional archive to another drive/SSD:        set AERONDEL_ARCHIVE_DIR=D:\AerondelBuild
rem Override UE path:                             set UE_ROOT=D:\Epic\UE_5.8
rem Day-to-day C++ compile is root Build.bat (incremental by default). This script always cooks.
setlocal
if "%UE_ROOT%"=="" set "UE_ROOT=C:\Program Files\Epic Games\UE_5.8"
set "PROJECT=C:\Dev\Aerondel-Unreal\Aerondel.uproject"
set "STAGE_OUT=C:\Dev\Aerondel-Unreal\Saved\StagedBuilds\Windows"
set "UAT=%UE_ROOT%\Engine\Build\BatchFiles\RunUAT.bat"

if /I "%~1"=="-noddc" set "AERONDEL_NO_DDC=1"

if not exist "%UAT%" (
  echo [Aerondel] RunUAT not found at "%UAT%". Set UE_ROOT to your Unreal 5.8 install folder.
  exit /b 1
)
if not exist "%PROJECT%" (
  echo [Aerondel] Project not found at "%PROJECT%".
  exit /b 1
)

rem Refuse to package a World that is only the small test or has no gameplay placements (see Content/Python/aerondel_full_world.py).
rem Override (not recommended):  set AERONDEL_ALLOW_PARTIAL=1
set "MARK=C:\Dev\Aerondel-Unreal\Saved\AerondelWorldBuild.json"
if not "%AERONDEL_ALLOW_PARTIAL%"=="1" (
  powershell -NoProfile -Command "$m = Get-Content -Raw '%MARK%' -ErrorAction Stop | ConvertFrom-Json; if ($m.nodes -lt 1 -or $m.mobs -lt 1 -or $m.mode -eq 'small') { Write-Host ('[Aerondel] World build is mode=' + $m.mode + ' nodes=' + $m.nodes + ' mobs=' + $m.mobs); exit 2 }; if ($m.mode -eq 'laptop') { Write-Host '[Aerondel] Packaging a laptop world build (full coverage; high-fidelity materials, festival decor and HLODs were skipped).' }; if ($m.mode -ne 'full' -and $m.mode -ne 'laptop') { Write-Host ('[Aerondel] World build is mode=' + $m.mode); exit 2 }" || (
    echo [Aerondel] The World map is missing, partial ^(small test^) or has no trees/rocks/fishing/monsters.
    echo [Aerondel] In the editor run  Aerondel ^> 0. BUILD FULL GAME WORLD  or  0L. BUILD FULL WORLD - LAPTOP  ^(or 4. Build World Blockout^), save, close the editor, then rerun this.
    exit /b 2
  )
)

set "EXTRA_ARGS="
if "%AERONDEL_NO_DDC%"=="1" (
  set "EXTRA_ARGS=%EXTRA_ARGS% -ddc=None"
  echo [Aerondel] Low-disk mode: skipping Zen DDC disk writes ^(-ddc=None^).
)
if not "%AERONDEL_ARCHIVE_DIR%"=="" (
  set "EXTRA_ARGS=%EXTRA_ARGS% -archive -archivedirectory="%AERONDEL_ARCHIVE_DIR%""
  echo [Aerondel] Archiving packaged build to %AERONDEL_ARCHIVE_DIR%
) else (
  echo [Aerondel] Skipping duplicate -archive copy to save disk space. Output: %STAGE_OUT%
)

echo [Aerondel] Packaging Win64 Development ... this takes a while; close the editor first.
call "%UAT%" BuildCookRun ^
  -project="%PROJECT%" ^
  -noP4 -utf8output ^
  -platform=Win64 -clientconfig=Development ^
  -build -cook -stage -pak -iostore -package ^
  -nocompileeditor -unattended ^
  -MaxParallelActions=1 ^
  %EXTRA_ARGS%
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
  echo [Aerondel] Packaging FAILED with code %RC%. Log: %APPDATA%\Unreal Engine\AutomationTool\Logs
  exit /b %RC%
)
if not "%AERONDEL_ARCHIVE_DIR%"=="" (
  echo [Aerondel] Done. Run %AERONDEL_ARCHIVE_DIR%\Windows\Aerondel.exe
) else (
  echo [Aerondel] Done. Run %STAGE_OUT%\Aerondel.exe
)
endlocal
