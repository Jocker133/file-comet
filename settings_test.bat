@echo off
setlocal enabledelayedexpansion
REM ============================================================================
REM  Test des REGLAGES (FileComet-UserData.json) par le vrai executable.
REM  L'application est lancee en mode --settings-roundtrip ENTREE SORTIE : elle charge
REM  ENTREE par le vrai chemin de lecture, reecrit tout dans SORTIE, et sort, sans fenetre.
REM  Le fichier de reglages de l'utilisateur n'est jamais ouvert (chemin impose avant toute
REM  lecture), et une SORTIE nommee comme lui est refusee.
REM
REM  Usage : settings_test.bat [chemin\vers\FileComet.exe]   (defaut : build\FileComet.exe)
REM  Prerequis : build.bat (l'exe) et test.bat (build\fc_tests.exe, qui compare les JSON).
REM  Les fichiers produits restent dans build\settings_test\ pour examen.
REM
REM  1. Defauts : "{}" -> deux allers-retours identiques octet pour octet (point fixe).
REM  2. Reglages complets (tests\settings\full.json, CHAQUE valeur differente de son defaut) :
REM     rien de perdu ni de change au premier aller-retour (hors "window" : pas de fenetre
REM     ici), puis point fixe.
REM  3. Fichier TRONQUE (tests\settings\broken.json) : mis de cote INTACT, defauts charges.
REM     (La copie la plus recente se trouve par son NOM horodate : copy et le renommage gardent
REM     la date de modification de l'original.)
REM  4. Une sortie nommee FileComet-UserData.json est refusee (code 2), rien n'est ecrit.
REM  Regenerer full.json apres l'ajout d'un reglage : tests\settings\make_full.py.
REM ============================================================================

set "EXE=%~1"
if "%EXE%"=="" set "EXE=build\FileComet.exe"
if not exist "%EXE%" ( echo ERREUR: %EXE% introuvable ^(lancer build.bat^) & exit /b 1 )
if not exist build\fc_tests.exe ( echo ERREUR: build\fc_tests.exe introuvable ^(lancer test.bat^) & exit /b 1 )
set "T=build\settings_test"
if not exist %T% mkdir %T%
set FAIL=0

REM --- 1. Defauts ---
> %T%\empty.json echo {}
call :rt %T%\empty.json %T%\def1.json || goto :next1
call :rt %T%\def1.json %T%\def2.json || goto :next1
fc /b %T%\def1.json %T%\def2.json >nul || ( echo [FAIL] defauts : le 2e aller-retour differe du 1er & set FAIL=1 & goto :next1 )
echo [ OK ] defauts : point fixe
:next1

REM --- 2. Reglages complets ---
call :rt tests\settings\full.json %T%\full1.json || goto :next2
build\fc_tests.exe --json-same tests\settings\full.json %T%\full1.json window
if errorlevel 1 ( echo [FAIL] complets : des reglages se perdent ou changent ^(ci-dessus^) & set FAIL=1 & goto :next2 )
call :rt %T%\full1.json %T%\full2.json || goto :next2
fc /b %T%\full1.json %T%\full2.json >nul || ( echo [FAIL] complets : le 2e aller-retour differe du 1er & set FAIL=1 & goto :next2 )
echo [ OK ] complets : tout se relit, point fixe
:next2

REM --- 3. Fichier tronque ---
copy /y tests\settings\broken.json %T%\broken_in.json >nul
call :rt %T%\broken_in.json %T%\broken_out.json || goto :next3
if exist %T%\broken_in.json ( echo [FAIL] tronque : le fichier n'a pas ete mis de cote & set FAIL=1 & goto :next3 )
set "ASIDE="
for /f "delims=" %%f in ('dir /b /o-n %T%\broken_in.unreadable-*.json 2^>nul') do if not defined ASIDE set "ASIDE=%%f"
if not defined ASIDE ( echo [FAIL] tronque : copie mise de cote introuvable & set FAIL=1 & goto :next3 )
fc /b tests\settings\broken.json "%T%\!ASIDE!" >nul || ( echo [FAIL] tronque : la copie mise de cote n'est pas intacte & set FAIL=1 & goto :next3 )
build\fc_tests.exe --json-same %T%\def1.json %T%\broken_out.json window
if errorlevel 1 ( echo [FAIL] tronque : ce ne sont pas les defauts qui ont ete charges & set FAIL=1 & goto :next3 )
echo [ OK ] tronque : mis de cote intact ^(!ASIDE!^), defauts charges
:next3

REM --- 4. Nom des vrais reglages refuse ---
if exist %T%\FileComet-UserData.json ( echo [FAIL] refus : %T%\FileComet-UserData.json existe deja, test impossible & set FAIL=1 & goto :next4 )
start "" /wait "%EXE%" --settings-roundtrip %T%\empty.json %T%\FileComet-UserData.json
if not "%ERRORLEVEL%"=="2" ( echo [FAIL] refus : code %ERRORLEVEL% au lieu de 2 & set FAIL=1 & goto :next4 )
if exist %T%\FileComet-UserData.json ( echo [FAIL] refus : le fichier a ete ecrit & set FAIL=1 & goto :next4 )
echo [ OK ] refus : une sortie nommee comme les vrais reglages n'est pas ecrite
:next4

if %FAIL%==0 ( echo. & echo REGLAGES : tout passe & exit /b 0 )
echo. & echo REGLAGES : ECHEC & exit /b 1

REM Aller-retour ENTREE -> SORTIE ; echoue si l'application ne rend pas 0 ou n'ecrit rien.
:rt
start "" /wait "%EXE%" --settings-roundtrip %1 %2
if not "%ERRORLEVEL%"=="0" ( echo [FAIL] %1 -^> %2 : code %ERRORLEVEL% & set FAIL=1 & exit /b 1 )
if not exist %2 ( echo [FAIL] %1 -^> %2 : rien d'ecrit & set FAIL=1 & exit /b 1 )
exit /b 0
