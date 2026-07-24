@echo off
setlocal enabledelayedexpansion

REM Soak test : rejoue le fuzzer en BOUCLE avec des graines tournantes (1, 2, 3, ...)
REM jusqu'a un echec ou Ctrl+C. Pour une validation longue facon SQLite.
REM   Usage : soak.bat [iterations_par_graine]   (defaut 50000)

if not exist build\fc_fuzz.exe (
    echo build\fc_fuzz.exe introuvable -- lance d'abord fuzz.bat.
    exit /b 1
)

REM Charger l'env MSVC pour que la DLL runtime ASan soit trouvee a l'execution.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if defined VSINSTALL call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

set "ITERS=%1"
if "%ITERS%"=="" set "ITERS=50000"
set /a seed=1

:loop
echo --- graine !seed! (x%ITERS%) ---
build\fc_fuzz.exe !seed! %ITERS%
if errorlevel 1 (
    echo.
    echo *** ECHEC a la graine !seed! -- rejouer : build\fc_fuzz.exe !seed! %ITERS%
    exit /b 1
)
set /a seed+=1
goto loop
