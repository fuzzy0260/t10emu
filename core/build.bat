@echo off
rem Build the emulator core as a DLL into core\build\
setlocal
set VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat
call "%VCVARS%" x64 >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /utf-8 /O2 /W3 /LD /Fobuild\ /Fe:build\t10core.dll u5cpu.c t10mach.c u5folder.c t10bt.c t10m4v.c t10vc1.c t10track.c u5plat.c t10zip.c t10fw.c t10session.c || exit /b 1
echo build ok
