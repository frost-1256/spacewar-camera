@echo off
rem Builds and test-signs the ARM64 package: EpiCam.sys, EpiCam.inf, epicam.cat and epicam.exe.
rem Output: build\driver and build. Set EWDK to the EWDK drive if it is not H:.
rem   build_epicam.cmd analyze     also runs the code analysis of the compiler (warnings only)
setlocal
if not defined EWDK set "EWDK=H:"
set "KIT=%EWDK%\Program Files\Windows Kits\10"
set "VER=10.0.28000.0"
set "WDF=1.31"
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

del /q "%PKG%\*" "%OUT%\EpiCam.sys" "%OUT%\EpiCam.inf" "%OUT%\epicam.cat" "%ROOT%\build\epicam.exe" >nul 2>&1

echo [1/6] compile and link EpiCam.sys
rem /forceInterlockedFunctions-: the out-of-line atomics live in the user-mode CRT.
set "KERNEL=/kernel /forceInterlockedFunctions- /external:I "%KIT%\Include\%VER%\km\crt" /external:I "%KIT%\Include\%VER%\shared" /external:I "%VC%\include""
"%BIN%\cl.exe" %COMMON% /std:c11 %KERNEL% /Fo"%OBJ%\core.obj" /Fd"%OBJ%\EpiCam_cl.pdb" "%SRC%core\epicam_core_all.c" || exit /b 1
"%BIN%\cl.exe" %COMMON% %CXX% %KERNEL% /Zc:threadSafeInit- ^
 /DKMDF_VERSION_MAJOR=1 /DKMDF_VERSION_MINOR=31 /DPOOL_ZERO_DOWN_LEVEL_SUPPORT=0 /DDEPRECATE_DDK_FUNCTIONS=1 ^
 /external:I "%KIT%\Include\%VER%\km" /external:I "%KIT%\Include\wdf\kmdf\%WDF%" ^
 /Fo"%OBJ%\driver.obj" /Fd"%OBJ%\EpiCam_cl.pdb" "%SRC%driver\driver.cxx" || exit /b 1
"%BIN%\link.exe" /NOLOGO /WX /MACHINE:ARM64 /DRIVER /SUBSYSTEM:NATIVE,10.00 /VERSION:10.0 /OSVERSION:10.0 /ENTRY:FxDriverEntry ^
 /INTEGRITYCHECK /NODEFAULTLIB /INCREMENTAL:NO /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /RELEASE /DEBUG ^
 /PDB:"%OUT%\EpiCam.pdb" /OUT:"%PKG%\EpiCam.sys" "%OBJ%\driver.obj" "%OBJ%\core.obj" /LIBPATH:"%KIT%\Lib\%VER%\km\arm64" ^
 "%KIT%\Lib\wdf\kmdf\arm64\%WDF%\WdfLdr.lib" "%KIT%\Lib\wdf\kmdf\arm64\%WDF%\WdfDriverEntry.lib" ^
 ntoskrnl.lib hal.lib "%KIT%\Lib\%VER%\um\arm64\arm64rt.lib" BufferOverflowFastFailK.lib || exit /b 1

echo [2/6] compile and link epicam.exe
"%BIN%\cl.exe" %COMMON% /std:c11 /MT /external:I "%VC%\include" /external:I "%KIT%\Include\%VER%\ucrt" ^
 /Fo"%OBJ%\tables.obj" /Fd"%OBJ%\epicam_cli_cl.pdb" "%SRC%core\epicam_tables.c" || exit /b 1
"%BIN%\cl.exe" %COMMON% %CXX% /EHsc /MT /external:I "%VC%\include" /external:I "%KIT%\Include\%VER%\ucrt" /external:I "%KIT%\Include\%VER%\um" ^
 /external:I "%KIT%\Include\%VER%\shared" /Fo"%OBJ%\cli.obj" /Fd"%OBJ%\epicam_cli_cl.pdb" "%SRC%cli\epicam.cxx" || exit /b 1
"%BIN%\link.exe" /NOLOGO /WX /MACHINE:ARM64 /SUBSYSTEM:CONSOLE,10.00 /INCREMENTAL:NO /DYNAMICBASE /NXCOMPAT /RELEASE /DEBUG ^
 /PDB:"%OBJ%\epicam_cli.pdb" /OUT:"%ROOT%\build\epicam.exe" "%OBJ%\cli.obj" "%OBJ%\tables.obj" /LIBPATH:"%VC%\lib\arm64" ^
 /LIBPATH:"%KIT%\Lib\%VER%\ucrt\arm64" /LIBPATH:"%KIT%\Lib\%VER%\um\arm64" kernel32.lib || exit /b 1

echo [3/6] no floating-point arithmetic in EpiCam.sys
"%BIN%\dumpbin.exe" /nologo /disasm:nobytes "%PKG%\EpiCam.sys" > "%OBJ%\EpiCam.asm" || exit /b 1
python "%ROOT%\tests\check_no_fp.py" "%OBJ%\EpiCam.asm" || exit /b 1

echo [4/6] sign, check EpiCam.inf
"%SIGNTOOL%" sign /fd SHA256 /s My /sha1 %CERT% "%PKG%\EpiCam.sys" || exit /b 1
"%SIGNTOOL%" sign /fd SHA256 /s My /sha1 %CERT% "%ROOT%\build\epicam.exe" || exit /b 1
copy /y "%SRC%driver\EpiCam.inf" "%PKG%\EpiCam.inf" >nul || exit /b 1
"%INFVERIF%" /w /v "%PKG%\EpiCam.inf" || exit /b 1

echo [5/6] catalog
rem This inf2cat has no newer ARM64 name than 10_GE_ARM64 (24H2).
"%INF2CAT%" /driver:"%PKG%" /os:10_CO_ARM64,10_NI_ARM64,10_GE_ARM64 /uselocaltime || exit /b 1
"%SIGNTOOL%" sign /fd SHA256 /s My /sha1 %CERT% "%PKG%\epicam.cat" || exit /b 1

echo [6/6] copy
copy /y "%PKG%\*" "%OUT%\" >nul || exit /b 1
echo BUILD_OK
