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
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /DARENA_POISON /I core /I ui /I render /I fs /I app /I tests /Fo:build\ /Fd:build\fc_tests.pdb /Fe:build\fc_tests.exe tests\tests.c ui\arena.c core\prof.c core\pool.c ui\ui.c ui\popup.c ui\scroll.c ui\ui_frame.c fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\mailtext.c fs\grepset.c fs\sigindex.c fs\query.c ui\utf8.c fs\fileops.c fs\viewsite.c fs\copyeng.c fs\mtp.c fs\binview.c app\i18n.c fs\tgadec.c fs\zipfmt.c fs\pullstream.c fs\lzma.c fs\tarfmt.c fs\sevenz.c fs\tarwrite.c fs\dircmp.c fs\deflate.c fs\zipwrite.c fs\gitfmt.c core\json.c core\strlist.c app\ctxlayout.c core\sha1.c core\fuzzy.c fs\unc.c fs\neterr.c app\netloc.c app\renamebatch.c app\labelcolor.c app\collections.c app\startmenu.c app\prunegate.c app\itemorder.c app\undo.c app\animframes.c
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
REM  Le kit (ui\) porte son propre garde-fou : sa demonstration, construite avec ses SEULS
REM  fichiers, pour les deux backends GPU (cf. ui\check.bat).
call "%~dp0ui\check.bat" "%~dp0build\kit"
if errorlevel 1 exit /b 1

exit /b 0
