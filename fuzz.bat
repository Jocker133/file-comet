@echo off
setlocal

if not exist build mkdir build

REM --- Charger l'environnement MSVC (comme build.bat / test.bat) ---
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo ERREUR: Visual Studio introuvable via vswhere.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

REM   /fsanitize=address = AddressSanitizer (debordements, OOB, use-after-free).
REM   Necessite le composant "C++ AddressSanitizer" de Visual Studio ; sinon on bascule
REM   automatiquement sans sanitizer (les invariants restent verifies).
set "SAN=/fsanitize=address"
set "COMMON=/nologo /W4 /std:c11 /utf-8 /Zi /DARENA_POISON /I core /I ui /I render /I fs /I app /I tests /Fo:build\ /Fd:build\"
REM Meme liste que test.bat : tests.c est commun aux deux, tout module qu'il appelle doit y etre.
set "MODS=ui\arena.c core\prof.c core\pool.c ui\ui.c ui\popup.c ui\scroll.c ui\ui_frame.c fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\mailtext.c fs\grepset.c fs\sigindex.c fs\query.c ui\utf8.c fs\fileops.c fs\viewsite.c fs\copyeng.c fs\mtp.c fs\binview.c app\i18n.c fs\tgadec.c fs\zipfmt.c fs\pullstream.c fs\lzma.c fs\tarfmt.c fs\sevenz.c fs\tarwrite.c fs\dircmp.c fs\deflate.c fs\zipwrite.c fs\gitfmt.c core\json.c core\strlist.c app\ctxlayout.c core\sha1.c core\fuzzy.c fs\unc.c fs\neterr.c app\netloc.c app\renamebatch.c app\labelcolor.c app\collections.c app\startmenu.c app\prunegate.c app\itemorder.c app\undo.c app\animframes.c"

echo === Compilation des tests unitaires (ASan) ===
cl %COMMON% %SAN% /Fe:build\fc_tests_asan.exe tests\tests.c %MODS%
if errorlevel 1 (
    echo.
    echo [!] ASan indisponible -- bascule SANS sanitizer.
    echo     Pour l'activer : installer "C++ AddressSanitizer" dans Visual Studio Installer.
    echo.
    set "SAN="
    cl %COMMON% /Fe:build\fc_tests_asan.exe tests\tests.c %MODS%
    if errorlevel 1 ( echo BUILD DES TESTS FAILED & exit /b 1 )
)

echo === Compilation du fuzzer ===
cl %COMMON% %SAN% /Fe:build\fc_fuzz.exe tests\fuzz.c %MODS%
if errorlevel 1 ( echo BUILD DU FUZZER FAILED & exit /b 1 )

echo.
if "%SAN%"=="" (
    echo [ASan INACTIF] invariants verifies, mais SANS detection memoire.
    echo                Installe "C++ AddressSanitizer" dans Visual Studio Installer
    echo                pour activer la detection de debordements / use-after-free.
) else (
    echo [ASan ACTIF] detection memoire activee.
)

echo.
echo === Tests unitaires ===
build\fc_tests_asan.exe
if errorlevel 1 ( echo TESTS UNITAIRES ECHOUES & exit /b 1 )

echo.
echo === Fuzzer (graine=%1) ===
REM   %3 = "trace" : ecrit l'iteration courante dans build\fuzz_trace.txt (pour retrouver un cas
REM   qui ne finit pas) ; %4 = numero d'iteration dont l'entree est posee dans build\fuzz_case.*
build\fc_fuzz.exe %1 %2 %3 %4
exit /b %errorlevel%
