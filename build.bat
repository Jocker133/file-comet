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
REM   /WX       ...et tout avertissement est une ERREUR. Sans ca ils s'accumulent : on en avait
REM             23, plus personne ne les lisait, et c'est precisement ce qui a permis a un vrai
REM             defaut de passer inapercu -- un appel a une fonction jamais declaree, noye au
REM             milieu des autres. Un avertissement qu'on ne lit plus ne protege de rien. Le
REM             build etait propre au moment de poser ce drapeau : c'est le seul instant ou il
REM             ne coute rien. Meme drapeau dans build-gl.bat et test.bat (chacun compile son
REM             propre jeu de fichiers, la protection doit couvrir les trois).
REM             Exception assumee : tools\make_ico.c ci-dessus, generateur d'icone jetable
REM             compile au niveau d'avertissement par defaut, hors du code de l'app.
REM   /std:c11  active C11 (pour _Alignof)
REM   /utf-8    source ET execution charset en UTF-8 (pour les chaines i18n accentuees)
REM   /Zi       infos de debug (.pdb)
REM   /Fo /Fd /Fe  redirigent .obj, .pdb et l'exe dans build\
REM   /link /SUBSYSTEM:WINDOWS  -> appli FENETREE (pas de console qui s'ouvre au lancement)
REM   /ENTRY:mainCRTStartup     -> on garde main() comme point d'entree (pas besoin de WinMain)
REM   /PDBALTPATH:%%_PDB%%      -> l'exe ne retient que le NOM du .pdb ("FileComet.pdb"), pas
REM             son chemin absolu : sans ca, le chemin complet du dossier de build sur la
REM             machine qui compile est grave en clair dans l'exe distribue. Le debogueur
REM             retrouve quand meme le .pdb (meme dossier que l'exe, ou chemin de symboles).
REM   Backend GPU : ui\renderer_d3d11.cpp (Direct3D 11). L'ancien backend OpenGL est
REM   conserve dans ui\renderer_gl.c (+ gl_loader.c/h) HORS build : pour y revenir,
REM   remplacer renderer_d3d11.cpp par "ui\gl_loader.c ui\renderer_gl.c".
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi %OPT% /I core /I ui /I render /I fs /I app /Fo:build\ /Fd:build\ /Fe:build\FileComet.exe main.c ui\arena.c core\prof.c core\json.c core\strlist.c ui\renderer_d3d11.cpp ui\ui.c ui\widgets.c ui\ui_frame.c ui\font.cpp fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\mailtext.c fs\grepset.c fs\sigindex.c fs\query.c fs\search.c fs\grepsearch.c app\grepop.c app\grepop_ui.c app\palkit.c app\gotopop.c app\cmdpal.c app\options.c app\bcpop.c fs\sizes.c core\pool.c ui\utf8.c fs\fileops.c fs\viewsite.c fs\copyeng.c fs\binview.c fs\watcher.c ui\theme.c render\icons.c render\thumbs.c fs\tgadec.c fs\places.c fs\unc.c fs\neterr.c fs\netconn.c fs\shares.c fs\treefind.c app\netloc.c app\i18n.c app\columns.c app\shellmenu.c ui\crashdump.c ui\appwin.c ui\popup.c ui\scroll.c ui\dropdown.c ui\field.c app\bookmarks.c app\folderview.c app\renamebatch.c app\labelcolor.c app\collections.c app\startmenu.c app\pickfolder.c app\prunegate.c app\itemorder.c app\undo.c app\tooltip.c app\quicklook.c app\saferename.c app\netlogin.c app\netadd.c app\ctxlayout.c app\ctxedit.c app\webui.c ui\ime.c app\settings.c app\menu.c app\tree.c app\commands.c app\pane.c app\tfpop.c ui\textedit.c ui\editfield.c app\tabsw.c fs\scan.c fs\mtp.c fs\nameindex.c fs\zipfmt.c fs\pullstream.c fs\lzma.c fs\tarfmt.c fs\sevenz.c fs\tarwrite.c fs\dircmp.c fs\deflate.c fs\zipwrite.c app\zipops.c app\copyui.c app\searchgone.c fs\gitstat.c fs\gitfmt.c core\sha1.c core\fuzzy.c app\tabs.c app\fileactions.c app\dragdrop.c app\arcclip.c app\foldercmp.c app\inspector.c app\animimg.c app\videoplay.c app\mediacover.c app\animframes.c app\pdfview.cpp build\app.res /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup %LINKOPT% /PDBALTPATH:%%_PDB%%
if errorlevel 1 (
    echo.
    echo BUILD FAILED
    exit /b 1
)

echo.
echo BUILD OK -^> build\FileComet.exe  [%MODE%]
