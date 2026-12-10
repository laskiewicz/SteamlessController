@echo off
setlocal
pushd "%~dp0" || exit /b 1

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo Visual Studio Installer's vswhere.exe was not found.
    set "BUILD_EXIT=1"
    goto :finish
)

set "VSINSTALL="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%I"
if not defined VSINSTALL (
    echo Visual Studio with the C++ x64 tools was not found.
    set "BUILD_EXIT=1"
    goto :finish
)

call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo Failed to initialize the Visual Studio x64 build environment.
    set "BUILD_EXIT=1"
    goto :finish
)

set "CMAKE_EXE="
for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
if not defined CMAKE_EXE set "CMAKE_EXE=%VSINSTALL%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" (
    echo CMake was not found. Install CMake or add it to PATH.
    set "BUILD_EXIT=1"
    goto :finish
)

set "CMAKE_GENERATOR=NMake Makefiles"
"%CMAKE_EXE%" --preset release
if errorlevel 1 (
    set "BUILD_EXIT=%ERRORLEVEL%"
    goto :finish
)

"%CMAKE_EXE%" --build --preset release
if errorlevel 1 (
    set "BUILD_EXIT=%ERRORLEVEL%"
    goto :finish
)

echo Release build completed successfully.
set "BUILD_EXIT=0"

:finish
popd
exit /b %BUILD_EXIT%
