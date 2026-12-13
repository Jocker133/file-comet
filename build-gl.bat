@echo off
setlocal

REM ============================================================================
REM  Build de VERIFICATION du backend OpenGL.
REM
REM  L'app se construit normalement avec le backend Direct3D 11 (build.bat). Le
REM  backend OpenGL vit en parallele et sert de base au futur portage Linux :
REM  D3D est propre a Windows, GL est portable.
REM
REM  Du code qui n'est jamais compile POURRIT (l'interface renderer.h bouge, le
REM  backend ne suit pas et personne ne le voit). Ce script existe pour eviter
REM  ca : il construit l'app COMPLETE en substituant renderer_gl.c a
REM  renderer_d3d11.cpp, sous un nom d'exe distinct pour ne pas ecraser le
REM  binaire normal. A relancer de temps en temps, et apres toute modification
REM  de renderer.h.
REM
REM  Sortie : build\FileComet-gl.exe
REM ============================================================================

if not exist build mkdir build
REM Objets dans un sous-dossier dedie : ne pas melanger avec ceux du build D3D
REM (memes noms de .obj, backends differents -> lien incoherent).
if not exist build\gl mkdir build\gl

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo ERREUR: Visual Studio introuvable via vswhere.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

REM La ressource (icone + manifeste) est produite par build.bat ; on la reutilise
REM si elle existe, sinon on s'en passe (ce build ne sert qu'a la verification).
set "RES="
if exist build\app.res set "RES=build\app.res"

REM Memes options que build.bat (/WX compris : un avertissement est une erreur), backend GPU
REM remplace :  renderer_d3d11.cpp  ->  gl_loader.c + renderer_gl.c
REM /PDBALTPATH : voir build.bat (pas de chemin absolu de la machine dans l'exe).
cl /nologo /W4 /WX /std:c11 /utf-8 /Zi /I core /I ui /I render /I fs /I app /Fo:build\gl\ /Fd:build\gl\ /Fe:build\FileComet-gl.exe main.c ui\arena.c core\prof.c core\json.c core\strlist.c ui\gl_loader.c ui\renderer_gl.c ui\ui.c ui\widgets.c ui\ui_frame.c ui\font.cpp fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\mailtext.c fs\grepset.c fs\sigindex.c fs\query.c fs\search.c fs\grepsearch.c app\grepop.c app\grepop_ui.c app\palkit.c app\gotopop.c app\cmdpal.c app\options.c app\bcpop.c fs\sizes.c core\pool.c ui\utf8.c fs\fileops.c fs\viewsite.c fs\copyeng.c fs\binview.c fs\watcher.c ui\theme.c render\icons.c render\thumbs.c fs\tgadec.c fs\places.c fs\unc.c fs\neterr.c fs\netconn.c fs\shares.c fs\treefind.c app\netloc.c app\i18n.c app\columns.c app\shellmenu.c ui\crashdump.c ui\appwin.c ui\popup.c ui\scroll.c ui\dropdown.c ui\field.c app\bookmarks.c app\folderview.c app\renamebatch.c app\labelcolor.c app\collections.c app\startmenu.c app\pickfolder.c app\prunegate.c app\itemorder.c app\undo.c app\tooltip.c app\quicklook.c app\saferename.c app\netlogin.c app\netadd.c app\ctxlayout.c app\ctxedit.c app\webui.c ui\ime.c app\settings.c app\menu.c app\tree.c app\commands.c app\pane.c app\tfpop.c ui\textedit.c ui\editfield.c app\tabsw.c fs\scan.c fs\mtp.c fs\nameindex.c fs\zipfmt.c fs\pullstream.c fs\lzma.c fs\tarfmt.c fs\sevenz.c fs\tarwrite.c fs\dircmp.c fs\deflate.c fs\zipwrite.c app\zipops.c app\copyui.c app\searchgone.c fs\gitstat.c fs\gitfmt.c core\sha1.c core\fuzzy.c app\tabs.c app\fileactions.c app\dragdrop.c app\arcclip.c app\foldercmp.c app\inspector.c app\animimg.c app\videoplay.c app\mediacover.c app\animframes.c app\pdfview.cpp %RES% /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:%%_PDB%%
if errorlevel 1 (
    echo.
    echo BUILD GL FAILED
    exit /b 1
)

echo.
echo BUILD GL OK -^> build\FileComet-gl.exe
