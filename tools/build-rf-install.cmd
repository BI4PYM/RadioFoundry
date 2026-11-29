@echo off
rem SPDX-License-Identifier: MIT
rem Build the standalone installer: dist\rf-install.exe, with the flasher and the pack writer inside.
rem Needs Python and PyInstaller on this machine; the .exe needs neither on the one it runs on.
setlocal
cd /d "%~dp0.."
python -m PyInstaller --onefile --windowed --name rf-install ^
  --paths tools\rfoundry --paths tools ^
  --hidden-import rfoundry --hidden-import rfoundry_packs ^
  --distpath dist --workpath build\pyinstaller --specpath build\pyinstaller ^
  tools\rf-install.py
if errorlevel 1 exit /b 1
echo dist\rf-install.exe
