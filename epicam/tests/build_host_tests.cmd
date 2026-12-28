@echo off
rem Builds and runs the host tests (x64, AddressSanitizer). Never touches device hardware.
rem   build_host_tests.cmd         all of them
rem   build_host_tests.cmd NAME    one of clock_test, diag_test, probe_test, driver_test, cli_test, tool_test, rx_test, raw_test
setlocal
if not defined EWDK set "EWDK=H:"
rem mutation_check.py brings the environment along, because setting it up takes longer than a test.
if not defined EPI_BUILD_ENV call "%EWDK%\BuildEnv\SetupBuildEnv.cmd" amd64 >nul 2>&1
@echo off
set "KIT=%EWDK%\Program Files\Windows Kits\10"
set "INCLUDE=%INCLUDE%;%KIT%\Include\10.0.28000.0\ucrt;%KIT%\Include\10.0.28000.0\um;%KIT%\Include\10.0.28000.0\shared"
set "LIB=%LIB%;%KIT%\Lib\10.0.28000.0\ucrt\x64;%KIT%\Lib\10.0.28000.0\um\x64"
for %%D in ("%~dp0..") do set "ROOT=%%~fD"
rem The sensor module files of the phone, to compare the register tables with.
rem Set EPI_SENSOR_FILES explicitly to opt into comparisons with external ROMs.
set "TESTS=%~1"
if not defined TESTS set "TESTS=clock_test diag_test probe_test driver_test cli_test tool_test rx_test raw_test stage_test isp_test"
for %%T in (%TESTS%) do call :run %%T || exit /b 1
echo HOST_TESTS_OK: %TESTS%
exit /b 0

:run
set "OUT=%ROOT%\build\test\%1"
if not exist "%OUT%" mkdir "%OUT%"
rem Only driver.cxx includes ^<wdf.h^>; the fakes shadow the kit.
set "FAKES="
if "%1"=="stage_test" set "FAKES=/I"%ROOT%\tests\fakes""
if "%1"=="driver_test" set "FAKES=/I"%ROOT%\tests\fakes""
set "FLAGS=/nologo /W4 /WX /O2 /Zi /MT /fsanitize=address /utf-8 /Fo"%OUT%\\" /Fd"%OUT%\\""
cl /c %FLAGS% /std:c11 "%ROOT%\src\core\epicam_core_all.c" || exit /b 1
rem mutation_check.py brings a finished test object along for bugs in the C files of the core.
set "TEST=%EPI_TEST_OBJ%\%1.obj"
if defined EPI_TEST_OBJ if exist "%TEST%" goto link
set "TEST=%OUT%\%1.obj"
cl /c %FLAGS% %FAKES% /EHsc /std:c++20 /permissive- "%ROOT%\tests\%1.cxx" || exit /b 1
:link
cl /nologo /MT /fsanitize=address /Zi /Fd"%OUT%\\" /Fe"%OUT%\%1.exe" "%TEST%" "%OUT%\epicam_core_all.obj" /link /INCREMENTAL:NO || exit /b 1
"%OUT%\%1.exe" || exit /b 1
exit /b 0
