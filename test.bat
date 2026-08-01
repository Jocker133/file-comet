@echo off
setlocal

if not exist build mkdir build

REM --- Charger l'environnement MSVC (comme build.bat) ---
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo ERREUR: Visual Studio introuvable via vswhere.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

REM --- Fixture ZIP (deflate reel) pour les tests zipfmt (best-effort : saute si absent) ---
powershell -NoProfile -Command "$d = Join-Path $env:TEMP 'fc_fixture'; New-Item -ItemType Directory -Force $d | Out-Null; $s = 'Bonjour File Comet ! ' * 200; [System.IO.File]::WriteAllText((Join-Path $d 'fixture.txt'), $s); Compress-Archive -Path (Join-Path $d 'fixture.txt') -DestinationPath build\fixture.zip -Force" >nul 2>&1

REM --- Compiler l'executable de tests (separe de l'app) ---
cl /nologo /W4 /std:c11 /utf-8 /Zi /I core /I render /I fs /I app /I tests /Fo:build\ /Fd:build\fc_tests.pdb /Fe:build\fc_tests.exe tests\tests.c core\arena.c render\ui.c fs\files.c fs\filter.c fs\search_match.c core\utf8.c fs\fileops.c app\i18n.c fs\zipfmt.c fs\unc.c app\netloc.c
if errorlevel 1 (
    echo.
    echo BUILD DES TESTS FAILED
    exit /b 1
)

echo.
echo === Execution des tests ===
build\fc_tests.exe
exit /b %errorlevel%
