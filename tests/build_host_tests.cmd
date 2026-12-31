@echo off
rem Builds and runs the host tests (x64, AddressSanitizer). Never touches device hardware.
rem   build_host_tests.cmd         all of them
rem   build_host_tests.cmd NAME    one of spmi_test, flash_test, driver_test, cli_test
setlocal
if not defined EWDK set "EWDK=H:"
rem mutation_check.py brings the environment along, because setting it up takes longer than a test.
if not defined EPI_BUILD_ENV call "%EWDK%\BuildEnv\SetupBuildEnv.cmd" amd64 >nul 2>&1
@echo off
set "KIT=%EWDK%\Program Files\Windows Kits\10"
set "INCLUDE=%INCLUDE%;%KIT%\Include\10.0.28000.0\ucrt;%KIT%\Include\10.0.28000.0\um;%KIT%\Include\10.0.28000.0\shared"
set "LIB=%LIB%;%KIT%\Lib\10.0.28000.0\ucrt\x64;%KIT%\Lib\10.0.28000.0\um\x64"
for %%D in ("%~dp0..") do set "ROOT=%%~fD"
set "TESTS=%~1"
if not defined TESTS set "TESTS=spmi_test flash_test driver_test cli_test cam_soc_profile_test"
for %%T in (%TESTS%) do call :run %%T || exit /b 1
echo HOST_TESTS_OK: %TESTS%
exit /b 0

:run
set "OUT=%ROOT%\build\test\%1"
if not exist "%OUT%" mkdir "%OUT%"
rem Only driver.cxx includes ^<wdf.h^>; the fakes shadow the kit.
set "FAKES="
if "%1"=="driver_test" set "FAKES=/I"%ROOT%\tests\fakes""
cl /nologo %FAKES% /EHsc /W4 /WX /O2 /Zi /MT /fsanitize=address /std:c++17 /permissive- /utf-8 /Fo"%OUT%\\" /Fd"%OUT%\\" /Fe"%OUT%\%1.exe" "%ROOT%\tests\%1.cxx" /link /INCREMENTAL:NO || exit /b 1
"%OUT%\%1.exe" || exit /b 1
exit /b 0
