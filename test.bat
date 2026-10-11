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
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /I core /I render /I fs /I app /I tests /Fo:build\ /Fd:build\fc_tests.pdb /Fe:build\fc_tests.exe tests\tests.c core\arena.c core\prof.c core\pool.c render\ui.c fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\grepset.c fs\sigindex.c fs\query.c core\utf8.c fs\fileops.c fs\binview.c app\i18n.c fs\zipfmt.c fs\unc.c app\netloc.c app\renamebatch.c app\labelcolor.c app\collections.c app\prunegate.c app\itemorder.c app\undo.c
if errorlevel 1 (
    echo.
    echo BUILD DES TESTS FAILED
    exit /b 1
)

echo.
echo === Execution des tests ===
build\fc_tests.exe
if errorlevel 1 exit /b 1

REM --- Verification du backend OpenGL ---
REM  Le backend GL n'est pas celui qu'on construit au quotidien : il ne compile
REM  que si on pense a le demander. Du code jamais compile pourrit -- l'interface
REM  renderer.h bouge, le backend ne suit pas, et personne ne le voit avant le
REM  jour du portage. Le rattacher aux tests remplace une discipline par une
REM  contrainte.
REM
REM  Il faut le build COMPLET, edition de liens comprise, pas un simple /c :
REM  une signature qui change dans renderer.h casse a la COMPILATION (un /c
REM  suffirait), mais une fonction AJOUTEE a renderer.h et jamais implementee en
REM  GL ne casse qu'au LIEN. C'est justement le cas le plus facile a laisser
REM  passer, puisque le build normal, lui, reste vert.
REM  Chemin du script courant (%~dp0) et non le repertoire de travail : test.bat
REM  doit marcher meme lance depuis ailleurs.
call "%~dp0build-gl.bat"
if errorlevel 1 (
    echo.
    echo VERIFICATION DU BACKEND OPENGL FAILED
    exit /b 1
)

REM --- Garde-fou du kit d'interface ---
REM  Une application minimale (demo\kit_demo.c) construite avec les SEULS fichiers du kit, et
REM  des chemins d'inclusion limites a core\ et render\ : ni app\, ni fs\. Le jour ou un element
REM  du kit inclut un en-tete de File Comet ou appelle une fonction de main.c, ce build casse --
REM  a la compilation (en-tete introuvable) ou au lien (symbole manquant).
if not exist build\kit mkdir build\kit
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /I core /I render /Fo:build\kit\ /Fd:build\kit\ /Fe:build\kit_demo.exe demo\kit_demo.c core\arena.c core\utf8.c render\ui.c render\ui_frame.c render\widgets.c render\theme.c render\font.cpp render\renderer_d3d11.cpp render\editfield.c render\textedit.c render\ime.c render\appwin.c render\crashdump.c /link user32.lib gdi32.lib >build\kit_demo.log 2>&1
if errorlevel 1 (
    type build\kit_demo.log
    echo.
    echo GARDE-FOU DU KIT D'INTERFACE FAILED : le kit depend de l'application
    exit /b 1
)
echo BUILD KIT OK -^> build\kit_demo.exe

exit /b 0
