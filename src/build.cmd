@echo off
setlocal
rem Any Visual Studio / Build Tools with the C++ x64 tools (found with vswhere), else the 2022 Community default path.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
rem G29Wheel.asi links against the standard Script Hook V DLL name (ScriptHookV.dll): the GTAVXR Suite's Mods > Add mod
rem only accepts an .asi that imports ScriptHookV.dll and stores a copy whose import says GTAVXRHost.dll. An .asi linked
rem straight to GTAVXRHost.dll is imported as not loadable (ASI_WITHOUT_SCRIPTHOOKV). The stub DLL is never shipped.
cl /nologo /c /O1 /MT /Fo:shv_stub.obj shv_stub.cpp || exit /b 1
link /nologo /DLL /NOENTRY /OUT:ScriptHookV.dll /IMPLIB:ScriptHookV.lib shv_stub.obj || exit /b 1
cl /nologo /std:c++17 /O2 /MT /W3 /EHsc /GS /c /Fo:g29wheel.obj g29wheel.cpp || exit /b 1
link /nologo /DLL /OUT:G29Wheel.asi /DEBUG:NONE /OPT:REF /OPT:ICF g29wheel.obj ScriptHookV.lib dinput8.lib dxguid.lib user32.lib kernel32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /W3 /EHsc /Fo:camera_test.obj /Fe:camera_test.exe camera_test.cpp /link dinput8.lib dxguid.lib user32.lib || exit /b 1
"%~dp0camera_test.exe" || exit /b 1
cl /nologo /std:c++17 /O2 /MT /W3 /EHsc /Fo:wheel_test.obj /Fe:wheel_test.exe wheel_test.cpp /link dinput8.lib dxguid.lib user32.lib || exit /b 1
"%~dp0wheel_test.exe" || exit /b 1
dumpbin /imports G29Wheel.asi >imports.txt
dumpbin /exports G29Wheel.asi >exports.txt
echo BUILD_AND_TEST_OK
