@echo off
setlocal

REM UndefinedBehaviorSanitizer via clang-cl : detecte overflow d'entiers signes, decalages
REM invalides, dereferencement nul, acces desalignes... -- une CLASSE de bugs differente
REM d'ASan. MSVC n'a pas UBSan ; il faut clang-cl (composant Visual Studio).
REM   Usage : ubsan.bat [graine] [iterations]

if not exist build mkdir build

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL ( echo ERREUR: Visual Studio introuvable via vswhere. & exit /b 1 )

set "CLANGCL=%VSINSTALL%\VC\Tools\Llvm\x64\bin\clang-cl.exe"
if not exist "%CLANGCL%" (
    echo [!] clang-cl introuvable :
    echo     %CLANGCL%
    echo.
    echo     UBSan necessite clang-cl : composant "C++ Clang Compiler for Windows"
    echo     dans Visual Studio Installer, charge de travail "Desktop development with C++".
    echo     Une fois installe, relance ubsan.bat.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

REM -fno-sanitize-recover=all : une UB AVORTE le programme (sinon elle est juste loggee).
set "SAN=-fsanitize=undefined -fno-sanitize-recover=all"
set "COMMON=/nologo /W4 /std:c11 /utf-8 /Zi /DARENA_POISON /I core /I ui /I render /I fs /I app /I tests /Fo:build\"
REM Meme liste que test.bat : tests.c est commun aux deux, tout module qu'il appelle doit y etre.
set "MODS=ui\arena.c core\prof.c core\pool.c ui\ui.c ui\popup.c ui\scroll.c ui\ui_frame.c fs\files.c fs\filter.c fs\search_match.c fs\grep.c fs\pdftext.c fs\officetext.c fs\mailtext.c fs\grepset.c fs\sigindex.c fs\query.c ui\utf8.c fs\fileops.c fs\viewsite.c fs\copyeng.c fs\mtp.c fs\binview.c app\i18n.c fs\tgadec.c fs\zipfmt.c fs\pullstream.c fs\lzma.c fs\tarfmt.c fs\sevenz.c fs\tarwrite.c fs\dircmp.c fs\deflate.c fs\zipwrite.c fs\gitfmt.c core\json.c core\strlist.c app\ctxlayout.c core\sha1.c core\fuzzy.c fs\unc.c fs\neterr.c app\netloc.c app\renamebatch.c app\labelcolor.c app\collections.c app\startmenu.c app\prunegate.c app\itemorder.c app\undo.c app\animframes.c"

echo === Compilation tests + fuzzer (UBSan / clang-cl) ===
"%CLANGCL%" %COMMON% %SAN% /Fe:build\fc_tests_ubsan.exe tests\tests.c %MODS%
if errorlevel 1 ( echo BUILD DES TESTS UBSAN FAILED & exit /b 1 )
"%CLANGCL%" %COMMON% %SAN% /Fe:build\fc_fuzz_ubsan.exe tests\fuzz.c %MODS%
if errorlevel 1 ( echo BUILD DU FUZZER UBSAN FAILED & exit /b 1 )

echo.
echo === Tests unitaires (UBSan) ===
build\fc_tests_ubsan.exe
if errorlevel 1 ( echo TESTS UNITAIRES ECHOUES & exit /b 1 )

echo.
echo === Fuzzer (UBSan) ===
build\fc_fuzz_ubsan.exe %1 %2
exit /b %errorlevel%
