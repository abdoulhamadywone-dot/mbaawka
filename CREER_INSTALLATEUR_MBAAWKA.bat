@echo off
title MBAAWKA - installateur avec ses visuels
rem Refait seulement l'installateur (sans recompiler le plugin) : dist\MBAAWKA-x.y.z-Windows-Setup.exe
cd /d "%~dp0"
set "ISCC="
if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if exist "%LocalAppData%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LocalAppData%\Programs\Inno Setup 6\ISCC.exe"
if not defined ISCC (
    echo ECHEC : Inno Setup introuvable > installateur_log.txt
    echo ECHEC : Inno Setup introuvable
    pause
    exit /b 1
)
"%ISCC%" "%~dp0installer\mbaawka.iss" > installateur_log.txt 2>&1
if errorlevel 1 (
    echo ECHEC >> installateur_log.txt
    echo ECHEC de la creation de l installateur - voir installateur_log.txt
    pause
    exit /b 1
)
echo OK >> installateur_log.txt
echo.
echo Installateur cree dans le dossier dist, avec l'icone et les images MBAAWKA.
explorer "%~dp0dist"
