@echo off
setlocal

REM --- Dossier de sortie ---
if not exist build mkdir build

REM --- Localiser Visual Studio et charger l'environnement MSVC (cl.exe) ---
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo ERREUR: Visual Studio introuvable via vswhere.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

REM --- Icone : generer build\comet.ico s'il manque (reutilise le dessin de la comete) ---
if not exist build\comet.ico (
    cl /nologo tools\make_ico.c /Fo:build\ /Fe:build\make_ico.exe >nul
    if errorlevel 1 ( echo ERREUR: compilation de make_ico.c & exit /b 1 )
    build\make_ico.exe
)

REM --- Ressources Win32 (icone + version + manifeste) -> build\app.res ---
rc /nologo /fo build\app.res app.rc
if errorlevel 1 ( echo ERREUR: compilation des ressources app.rc & exit /b 1 )

REM --- Mode : "build.bat" = RELEASE optimise (defaut) ; "build.bat debug" = pas-a-pas ---
REM   On garde TOUJOURS /Zi : les infos de debug (.pdb) vont dans le .pdb, PAS dans l'exe,
REM   donc on peut diagnostiquer un crash dans les deux modes (exe leger quand meme).
REM   RELEASE : /O2 optimise + /Gy /Gw decoupent par fonction/donnee pour que le linker
REM             /OPT:REF jette le code mort (gros gain : ~430 Ko vs ~2 Mo) + /OPT:ICF fusionne
REM             les fonctions identiques (templates WRL de pdfview). Asserts GARDES (pas de
REM             /DNDEBUG) -> comportement identique au debug, juste optimise.
REM   DEBUG   : /Od (aucune optimisation) -> pas-a-pas fidele (pas d'inlining/reordonnancement),
REM             le linker reste en mode /DEBUG complet. Pour "deboguer comme avant".
set "OPT=/O2 /Gy /Gw"
set "LINKOPT=/OPT:REF /OPT:ICF"
set "MODE=RELEASE (optimise)"
if /i "%~1"=="debug" (
    set "OPT=/Od"
    set "LINKOPT="
    set "MODE=DEBUG (pas-a-pas, non optimise)"
)
echo [Mode : %MODE%]

REM --- Compilation ---
REM   /nologo   pas de baniere
REM   /W4       niveau d'avertissements eleve (utile pour apprendre)
REM   /std:c11  active C11 (pour _Alignof)
REM   /utf-8    source ET execution charset en UTF-8 (pour les chaines i18n accentuees)
REM   /Zi       infos de debug (.pdb)
REM   /Fo /Fd /Fe  redirigent .obj, .pdb et l'exe dans build\
REM   /link /SUBSYSTEM:WINDOWS  -> appli FENETREE (pas de console qui s'ouvre au lancement)
REM   /ENTRY:mainCRTStartup     -> on garde main() comme point d'entree (pas besoin de WinMain)
REM   Backend GPU : render\renderer_d3d11.cpp (Direct3D 11). L'ancien backend OpenGL est
REM   conserve dans render\renderer_gl.c (+ gl_loader.c/h) HORS build : pour y revenir,
REM   remplacer renderer_d3d11.cpp par "render\gl_loader.c render\renderer_gl.c".
cl /nologo /W4 /std:c11 /utf-8 /Zi %OPT% /I core /I render /I fs /I app /Fo:build\ /Fd:build\ /Fe:build\FileComet.exe main.c core\arena.c core\prof.c core\json.c render\renderer_d3d11.cpp render\ui.c render\widgets.c render\font.cpp fs\files.c fs\filter.c fs\search_match.c fs\search.c fs\sizes.c core\pool.c core\utf8.c fs\fileops.c fs\watcher.c render\theme.c render\icons.c render\thumbs.c fs\places.c fs\unc.c fs\shares.c fs\treefind.c app\netloc.c app\i18n.c app\columns.c app\shellmenu.c app\bookmarks.c app\settings.c app\menu.c app\tree.c app\commands.c app\pane.c app\tfpop.c app\textedit.c app\editfield.c app\tabsw.c fs\scan.c fs\nameindex.c fs\zipfmt.c app\tabs.c app\fileactions.c app\dragdrop.c app\inspector.c app\pdfview.cpp build\app.res /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup %LINKOPT%
if errorlevel 1 (
    echo.
    echo BUILD FAILED
    exit /b 1
)

echo.
echo BUILD OK -^> build\FileComet.exe  [%MODE%]
