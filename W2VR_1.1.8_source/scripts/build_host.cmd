@echo off
setlocal
set "XR_SDK=%~1"
if not defined XR_SDK set "XR_SDK=%~dp0..\build\openxr-sdk"
for %%I in ("%XR_SDK%") do set "XR_SDK=%%~fI"
set "XR_LOADER=%XR_SDK%\lib\openxr_loader.lib"
if not exist "%XR_LOADER%" (
    echo Pass an installed static OpenXR SDK directory or build the loader as described in README.md.
    exit /b 1
)
for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_INSTALL=%%I"
if not defined VS_INSTALL (
    echo Visual Studio with the MSVC x64 tools is required.
    exit /b 1
)
call "%VS_INSTALL%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
pushd "%~dp0.."
set "BRIDGE=third_party\xrbridge"
if not exist build\host mkdir build\host
cl /nologo /O2 /MD /EHsc /std:c++17 /utf-8 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX ^
    /DXR_USE_PLATFORM_WIN32 /DXR_USE_GRAPHICS_API_D3D11 /I"%BRIDGE%\include" /I"%XR_SDK%\include" ^
    /Fobuild\host\ /Febuild\XrBridgeHost.exe "%BRIDGE%\src\host\main.cpp" "%BRIDGE%\src\host\log.cpp" ^
    /link /SUBSYSTEM:WINDOWS "%XR_LOADER%" ^
    user32.lib gdi32.lib d3d11.lib dxgi.lib dxguid.lib advapi32.lib shlwapi.lib pathcch.lib ole32.lib shell32.lib d3dcompiler.lib
set "BUILD_RESULT=%ERRORLEVEL%"
popd
exit /b %BUILD_RESULT%
