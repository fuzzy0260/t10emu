@echo off
rem The core as the phone gets it (the NDK's clang, -O3, unsigned char), but for this PC: core\build\clang\t10core.dll.
rem To run a check with it: set T10CORE=<full path of that DLL>, then python core\test\session_check.py
setlocal
if not defined NDK set NDK=E:\Android\Sdk\ndk\28.2.13676358
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist build\clang mkdir build\clang
for %%f in (u5cpu t10mach u5folder t10bt t10m4v t10vc1 t10track u5plat t10zip t10fw t10session) do (
  "%NDK%\toolchains\llvm\prebuilt\windows-x86_64\bin\clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /utf-8 /clang:-O3 /clang:-funsigned-char -Wno-unused-function -Wno-misleading-indentation -Wno-deprecated-declarations /MT /c /Fobuild\clang\%%f.obj %%f.c || exit /b 1
)
link /nologo /DLL /OUT:build\clang\t10core.dll build\clang\*.obj || exit /b 1
echo build ok
