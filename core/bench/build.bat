@echo off
rem Build the speed test with both compilers: core\build\bench\msvc.exe and clang.exe (the phone's compiler and options)
setlocal
if not defined NDK set NDK=E:\Android\Sdk\ndk\28.2.13676358
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>nul || exit /b 1
cd /d "%~dp0.."
if not exist build\bench mkdir build\bench
set SRC=bench\bench.c u5cpu.c t10mach.c t10bt.c t10m4v.c t10vc1.c
cl /nologo /utf-8 /O2 /W3 /MT /I. /Fobuild\bench\ /Fe:build\bench\msvc.exe %SRC% >build\bench\log.txt || (type build\bench\log.txt & exit /b 1)
findstr /c:"warning" build\bench\log.txt
if not exist build\bench\clang mkdir build\bench\clang
for %%f in (bench\bench u5cpu t10mach t10bt t10m4v t10vc1) do (
  "%NDK%\toolchains\llvm\prebuilt\windows-x86_64\bin\clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /utf-8 /clang:-O3 /clang:-funsigned-char -Wno-unused-function -Wno-misleading-indentation -Wno-deprecated-declarations /MT /I. /c /Fobuild\bench\clang\%%~nf.obj %%f.c || exit /b 1
)
link /nologo /OUT:build\bench\clang.exe build\bench\clang\*.obj || exit /b 1
echo build ok
