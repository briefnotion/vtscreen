@echo off
rem Windows counterpart of run_tests.sh, with Visual C++ (Visual Studio 2019 or later,
rem "Desktop development with C++"): build the tests with warnings as errors and run them.
rem The tests of drawings made of shapes need vtpen: set VTPEN to its folder, or put it next
rem to this repository.
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
where cl >nul 2>nul
if errorlevel 1 (
    if not exist "%VSWHERE%" (
        echo Visual C++ not found. Install Visual Studio with "Desktop development with C++",
        echo or run this from an "x64 Native Tools Command Prompt".
        exit /b 1
    )
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if defined VSDIR call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
where cl >nul 2>nul
if errorlevel 1 (
    echo Could not set up the Visual C++ compiler.
    exit /b 1
)

if not defined VTPEN set "VTPEN=..\..\vtpen"
set "OUT=%TEMP%\vtscreen_tests_%RANDOM%"
mkdir "%OUT%"
set "CF=/nologo /std:c++17 /O1 /EHsc /utf-8 /W3 /WX"
set FAIL=0
for %%t in (retained_tests attr_tests image_tests sixel_tests) do (
    cl %CF% /Fo"%OUT%\\" /Fe:"%OUT%\%%t.exe" %%t.cpp >"%OUT%\%%t.log" || (type "%OUT%\%%t.log" & set FAIL=1)
)
cl %CF% /Fo"%OUT%\\" /Fe:"%OUT%\regis_tests_plain.exe" regis_tests.cpp >"%OUT%\regis_plain.log" || (type "%OUT%\regis_plain.log" & set FAIL=1)
set VECTOR_TESTS=no
if exist "%VTPEN%\include\vtpen_regis.h" if exist "%VTPEN%\tests\regis_decode.h" set VECTOR_TESTS=yes
if "%VECTOR_TESTS%"=="yes" (
    cl %CF% /I"%VTPEN%\include" /I"%VTPEN%\tests" /Fo"%OUT%\\" /Fe:"%OUT%\vector_tests.exe" vector_tests.cpp >"%OUT%\vector.log" || (type "%OUT%\vector.log" & set FAIL=1)
    cl %CF% /I"%VTPEN%\include" /Fo"%OUT%\\" /Fe:"%OUT%\regis_tests.exe" regis_tests.cpp >"%OUT%\regis.log" || (type "%OUT%\regis.log" & set FAIL=1)
) else (
    echo vtpen not found ^(set VTPEN to its folder^): the vector tests are skipped
)
for %%t in (retained_tests attr_tests image_tests sixel_tests regis_tests_plain) do (
    "%OUT%\%%t.exe" || set FAIL=1
)
if "%VECTOR_TESTS%"=="yes" (
    "%OUT%\vector_tests.exe" || set FAIL=1
    "%OUT%\regis_tests.exe" || set FAIL=1
)
rmdir /s /q "%OUT%"
if "%FAIL%"=="1" (
    echo tests FAILED
    exit /b 1
)
