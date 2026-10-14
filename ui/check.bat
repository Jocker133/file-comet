@echo off
REM ui\check.bat -- GARDE-FOU DU KIT D'INTERFACE.
REM
REM Construit la demonstration (demo\kit_demo.c) avec les SEULS fichiers de ce dossier et un seul
REM chemin d'inclusion, ce dossier. Le jour ou un element du kit inclut un en-tete d'une
REM application ou appelle une de ses fonctions, ce build casse -- a la compilation (en-tete
REM introuvable) ou au lien (symbole manquant). Deux fois : une par backend GPU (Direct3D 11,
REM OpenGL), car un backend qu'on ne compile pas pourrit sans que personne ne le voie.
REM
REM Le script voyage avec le kit : chaque application qui en embarque une copie peut verifier que
REM sa copie se suffit a elle-meme.
REM
REM Usage : check.bat [dossier de sortie]      (defaut : ..\build\kit, a cote de ce dossier)
setlocal
set "UI=%~dp0"
set "OUT=%~1"
if "%OUT%"=="" set "OUT=%UI%..\build\kit"

REM Environnement MSVC : deja charge par l'appelant, sinon on le charge.
REM (Sans bloc entre parentheses : celle de "ProgramFiles(x86)" le refermerait, et une variable
REM posee dans un bloc n'y est pas encore visible.)
where cl >nul 2>&1
if not errorlevel 1 goto :env_ok
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL echo ERREUR: Visual Studio introuvable via vswhere.& exit /b 1
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
where cl >nul 2>&1
if errorlevel 1 echo ERREUR: environnement MSVC non charge (vcvars64.bat).& exit /b 1
:env_ok

set COMMON="%UI%demo\kit_demo.c" "%UI%arena.c" "%UI%utf8.c" "%UI%ui.c" "%UI%ui_frame.c" "%UI%widgets.c" "%UI%theme.c" "%UI%font.cpp" "%UI%editfield.c" "%UI%textedit.c" "%UI%ime.c" "%UI%appwin.c" "%UI%popup.c" "%UI%scroll.c" "%UI%dropdown.c" "%UI%field.c" "%UI%crashdump.c"

REM Un sous-dossier par backend : les .obj communs ne doivent pas se melanger.
if not exist "%OUT%\d3d11" mkdir "%OUT%\d3d11"
if not exist "%OUT%\gl"    mkdir "%OUT%\gl"

pushd "%OUT%\d3d11"
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /I "%UI%." /Fe:kit_demo.exe %COMMON% "%UI%renderer_d3d11.cpp" /link user32.lib gdi32.lib >kit_demo.log 2>&1
set "ERR=%errorlevel%"
popd
if not "%ERR%"=="0" (
    type "%OUT%\d3d11\kit_demo.log"
    echo.
    echo GARDE-FOU DU KIT FAILED [Direct3D 11] : le kit ne se suffit pas a lui-meme
    exit /b 1
)

pushd "%OUT%\gl"
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /I "%UI%." /Fe:kit_demo.exe %COMMON% "%UI%gl_loader.c" "%UI%renderer_gl.c" /link user32.lib gdi32.lib >kit_demo.log 2>&1
set "ERR=%errorlevel%"
popd
if not "%ERR%"=="0" (
    type "%OUT%\gl\kit_demo.log"
    echo.
    echo GARDE-FOU DU KIT FAILED [OpenGL] : le kit ne se suffit pas a lui-meme
    exit /b 1
)

echo BUILD KIT OK -^> %OUT%\d3d11\kit_demo.exe, %OUT%\gl\kit_demo.exe
exit /b 0
