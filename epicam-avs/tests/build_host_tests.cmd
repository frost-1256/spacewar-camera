@echo off
rem Builds and runs the host tests (x64, AddressSanitizer). Never touches device hardware.
setlocal
if not defined EWDK set "EWDK=H:"
if not defined EPI_BUILD_ENV call "%EWDK%\BuildEnv\SetupBuildEnv.cmd" amd64 >nul 2>&1
@echo off
set "KIT=%EWDK%\Program Files\Windows Kits\10"
set "INCLUDE=%INCLUDE%;%KIT%\Include\10.0.28000.0\ucrt;%KIT%\Include\10.0.28000.0\um;%KIT%\Include\10.0.28000.0\shared"
set "LIB=%LIB%;%KIT%\Lib\10.0.28000.0\ucrt\x64;%KIT%\Lib\10.0.28000.0\um\x64"
for %%D in ("%~dp0..") do set "ROOT=%%~fD"
set "OUT=%ROOT%\build\tests"
if not exist "%OUT%" mkdir "%OUT%"
python "%ROOT%\tests\check_interfaces.py" || exit /b 1
pushd "%OUT%"
rem EPI_PART: only the part of that name, see main in avs_test.cxx
if "%EPI_PART%"=="stage3" goto stage3
call :run asan %EPI_PART%
if errorlevel 1 exit /b 1
if defined EPI_PART exit /b 0
call :run release bench
if errorlevel 1 exit /b 1
popd
echo AVS_HOST_OK
exit /b 0
:run
set "FLAGS=/nologo /W4 /WX /O2 /Zi /MT /utf-8"
if "%1"=="asan" set "FLAGS=%FLAGS% /fsanitize=address"
cl /c %FLAGS% /std:c11 "%ROOT%\..\epicam\src\core\epicam_core_all.c" || exit /b 1
cl %FLAGS% /std:c++20 /EHsc /permissive- "%ROOT%\tests\avs_test.cxx" epicam_core_all.obj /Fe%1.exe /link /INCREMENTAL:NO || exit /b 1
"%OUT%\%1.exe" %2 || exit /b 1
exit /b 0



:stage3
set "FLAGS=/nologo /W4 /WX /O2 /Z7 /MT /utf-8 /fsanitize=address"
cl /c %FLAGS% /std:c11 "%ROOT%\..\epicam\src\core\epicam_core_all.c" || exit /b 1
cl /c /MP %FLAGS% /std:c++20 /EHsc /permissive- "%ROOT%\tests\avs_test.cxx" "%ROOT%\..\epicam\tests\isp_test.cxx" || exit /b 1
for %%T in (avs_test isp_test) do (
    cl %FLAGS% %%T.obj epicam_core_all.obj /Fe%%T.exe /link /INCREMENTAL:NO || exit /b 1
)
"%OUT%\isp_test.exe" || exit /b 1
"%OUT%\avs_test.exe" stage3 || exit /b 1
popd
echo AVS_STAGE3_OK
exit /b 0
