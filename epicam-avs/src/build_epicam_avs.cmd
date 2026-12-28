@echo off
rem Output: build\driver and build. Set EWDK to the EWDK drive if it is not H:.
rem   build_epicam_avs.cmd analyze     also runs the code analysis of the compiler (warnings only)
setlocal
if not defined EWDK set "EWDK=H:"
set "KIT=%EWDK%\Program Files\Windows Kits\10"
set "VER=10.0.28000.0"

if not defined CERT (
  echo Set CERT to your test-signing certificate SHA-1 thumbprint ^(CurrentUser\My^).
  exit /b 1
)
set "VC="
for /d %%D in ("%EWDK%\Program Files\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\*") do set "VC=%%D"
if not defined VC (
  echo MSVC not found on %EWDK%
  exit /b 1
)
set "CL=" & set "_CL_=" & set "LINK=" & set "_LINK_=" & set "INCLUDE=" & set "LIB="
set "BIN=%VC%\bin\Hostx64\arm64"
set "PATH=%VC%\bin\Hostx64\x64;%PATH%"
set "SIGNTOOL=%KIT%\bin\%VER%\x64\signtool.exe"
set "INF2CAT=%KIT%\bin\%VER%\x86\inf2cat.exe"
set "INFVERIF=%KIT%\Tools\%VER%\x64\infverif.exe"
set "SRC=%~dp0"
for %%D in ("%~dp0..") do set "ROOT=%%~fD"
set "OUT=%ROOT%\build\driver"
set "OBJ=%ROOT%\build\obj"
rem inf2cat takes every file of a directory, so the package gets its own.
set "PKG=%OBJ%\package"
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%PKG%" mkdir "%PKG%"
set "CXX=/std:c++17 /permissive-"
set "COMMON=/nologo /c /W4 /WX /O2 /GS /Gy /Zi /utf-8 /external:W0 /D_ARM64_ /DARM64 /D_WIN64 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /DNTDDI_VERSION=0x0A00000C"
if /i "%~1"=="analyze" set "COMMON=%COMMON% /analyze /analyze:WX- /analyze:external-"


del /q "%PKG%\*" >nul 2>&1
"%KIT%\bin\%VER%\x64\rc.exe" /nologo /fo "%OBJ%\version.res" "%SRC%version.rc" || exit /b 1
echo [1/5] compile and link EpiCamAvs.sys
rem /forceInterlockedFunctions-: the out-of-line atomics live in the user-mode CRT.
set "KERNEL=/kernel /forceInterlockedFunctions- /external:I "%KIT%\Include\%VER%\km\crt" /external:I "%KIT%\Include\%VER%\shared" /external:I "%VC%\include""
"%BIN%\cl.exe" %COMMON% /std:c11 %KERNEL% /Fo"%OBJ%\core.obj" /Fd"%OBJ%\EpiCamAvs_cl.pdb" "%ROOT%\..\epicam\src\core\epicam_core_all.c" || exit /b 1
"%BIN%\cl.exe" %COMMON% %CXX% %KERNEL% /Zc:threadSafeInit- ^
 /external:I "%KIT%\Include\%VER%\km" ^
 /Fo"%OBJ%\driver.obj" /Fd"%OBJ%\EpiCamAvs_cl.pdb" "%SRC%driver.cxx" || exit /b 1
"%BIN%\link.exe" /NOLOGO /WX /MACHINE:ARM64 /DRIVER /SUBSYSTEM:NATIVE,10.00 /VERSION:10.0 /OSVERSION:10.0 /ENTRY:GsDriverEntry ^
 /INTEGRITYCHECK /NODEFAULTLIB /INCREMENTAL:NO /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /RELEASE /DEBUG ^
 /PDB:"%OUT%\EpiCamAvs.pdb" /OUT:"%PKG%\EpiCamAvs.sys" "%OBJ%\driver.obj" "%OBJ%\core.obj" "%OBJ%\version.res" /LIBPATH:"%KIT%\Lib\%VER%\km\arm64" ^
 ks.lib ksguid.lib ntoskrnl.lib hal.lib "%KIT%\Lib\%VER%\um\arm64\arm64rt.lib" BufferOverflowFastFailK.lib || exit /b 1

echo [2/5] no floating-point arithmetic in EpiCamAvs.sys
"%BIN%\dumpbin.exe" /nologo /disasm:nobytes "%PKG%\EpiCamAvs.sys" > "%OBJ%\EpiCamAvs.asm" || exit /b 1
python "%ROOT%\..\epicam\tests\check_no_fp.py" "%OBJ%\EpiCamAvs.asm" || exit /b 1

echo [3/5] sign, check EpiCamAvs.inf
"%SIGNTOOL%" sign /fd SHA256 /s My /sha1 %CERT% "%PKG%\EpiCamAvs.sys" || exit /b 1
copy /y "%SRC%EpiCamAvs.inf" "%PKG%\EpiCamAvs.inf" >nul || exit /b 1
"%INFVERIF%" /w /v "%PKG%\EpiCamAvs.inf" || exit /b 1

echo [4/5] catalog
rem This inf2cat has no newer ARM64 name than 10_GE_ARM64 (24H2).
"%INF2CAT%" /driver:"%PKG%" /os:10_CO_ARM64,10_NI_ARM64,10_GE_ARM64 /uselocaltime || exit /b 1
"%SIGNTOOL%" sign /fd SHA256 /s My /sha1 %CERT% "%PKG%\epicamavs.cat" || exit /b 1

echo [5/5] copy
copy /y "%PKG%\*" "%OUT%\" >nul || exit /b 1
echo BUILD_OK
