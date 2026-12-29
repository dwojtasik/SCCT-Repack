@echo off
setlocal EnableExtensions
cd /d "%~dp0"

if not exist ".venv\Scripts\pyinstaller.exe" (
    echo Run setup_venv.bat first.
    exit /b 1
)

set "PYI=.venv\Scripts\pyinstaller.exe"
set "DIST=dist"
set "WORK=build"
rem --noupx: UPX-packed EXEs are flagged by many antivirus engines
set "OPTS=--noconfirm --clean --onefile --console --noupx --distpath %DIST% --workpath %WORK% --specpath %WORK%"
set "GUI_OPTS=--noconfirm --clean --onefile --windowed --noupx --distpath %DIST% --workpath %WORK% --specpath %WORK%"
set "SEVENZR=vendor\7zr.exe"

echo Writing version resources ...
".venv\Scripts\python.exe" make_version_files.py "%WORK%"
if errorlevel 1 exit /b 1

echo Building onefile EXEs ...
"%PYI%" %OPTS% --name unpack --version-file "%~dp0%WORK%\version_unpack.txt" unpack.py
if errorlevel 1 exit /b 1
"%PYI%" %OPTS% --name pack --version-file "%~dp0%WORK%\version_pack.txt" pack.py
if errorlevel 1 exit /b 1
"%PYI%" %OPTS% --name patch_exe --version-file "%~dp0%WORK%\version_patch_exe.txt" patch_exe.py
if errorlevel 1 exit /b 1
"%PYI%" %OPTS% --name remaster_patch_exe --version-file "%~dp0%WORK%\version_remaster_patch_exe.txt" --add-data "%~dp0scct\data\Remaster.dll;scct\data" --add-data "%~dp0scct\data\Localization;scct\data\Localization" remaster_patch_exe.py
if errorlevel 1 exit /b 1

rem The installer bundles 7zr.exe (7-Zip .7z extractor, LGPL): Enhanced SCCT releases are
rem .7z archives with the BCJ2 filter, which no Python library can unpack.
if not exist "%SEVENZR%" (
    echo Downloading 7zr.exe from 7-zip.org ...
    if not exist vendor mkdir vendor
    powershell -NoProfile -ExecutionPolicy Bypass -Command "[Net.ServicePointManager]::SecurityProtocol = 'Tls12'; Invoke-WebRequest -UseBasicParsing -Uri 'https://www.7-zip.org/a/7zr.exe' -OutFile '%SEVENZR%'"
    if errorlevel 1 exit /b 1
)
"%PYI%" %GUI_OPTS% --name remaster_installer --version-file "%~dp0%WORK%\version_remaster_installer.txt" --add-binary "%~dp0%SEVENZR%;." remaster_installer.py
if errorlevel 1 exit /b 1

rem Wine 9.0 starts them with a broken output handle when their output goes to a file (a file
rem manager, a launcher's log), and Python 3.13 stops at start: fix_wine_stdio.py makes the EXEs drop
rem such a handle before Python starts (no change on Windows).
echo Making the EXEs start on Wine ...
".venv\Scripts\python.exe" fix_wine_stdio.py "%DIST%\unpack.exe" "%DIST%\pack.exe" "%DIST%\patch_exe.exe" "%DIST%\remaster_patch_exe.exe" "%DIST%\remaster_installer.exe"
if errorlevel 1 exit /b 1

echo.
echo Built:
echo   %DIST%\unpack.exe
echo   %DIST%\pack.exe
echo   %DIST%\patch_exe.exe
echo   %DIST%\remaster_patch_exe.exe
echo   %DIST%\remaster_installer.exe
exit /b 0
