@echo off
rem Build win\t10emu\t10emu.exe. Needs Visual Studio (C++) and Python with Pillow. Set PYTHON to use another python.exe.
setlocal
if "%PYTHON%"=="" set PYTHON=python
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>nul || exit /b 1
cd /d "%~dp0"
"%PYTHON%" gen.py || exit /b 1
if not exist t10emu mkdir t10emu
rc /nologo /fo build\app.res build\app.rc || exit /b 1
cd build
set C=..\..\core
cl /nologo /c /MP4 /O2 /W3 /MT /utf-8 %C%\u5cpu.c %C%\t10mach.c %C%\u5folder.c %C%\t10bt.c %C%\t10m4v.c %C%\t10vc1.c %C%\t10track.c %C%\u5plat.c %C%\t10zip.c %C%\t10fw.c %C%\t10session.c || exit /b 1
cl /nologo /c /O2 /W3 /MT /EHsc /std:c++17 /utf-8 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /I. /I.. /I%C% ..\main.cpp ..\player.cpp || exit /b 1
link /nologo /subsystem:windows /manifest:no /implib:t10.lib /out:t10emu.exe *.obj app.res user32.lib gdi32.lib gdiplus.lib winmm.lib ole32.lib shell32.lib shlwapi.lib || exit /b 1
cd ..
copy /y build\t10emu.exe t10emu\t10emu.exe >nul || echo win\t10emu\t10emu.exe is running and was not replaced; the new one is win\build\t10emu.exe
echo build ok
