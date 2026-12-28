@echo off
setlocal
set "ROOT=%~dp0"
set "MODE=%~1"
set "TYPE="
if "%MODE%"=="" set "MODE=dev"
if /i "%MODE%"=="dev" set "MODE=dev" & set "TYPE=RelWithDebInfo"
if /i "%MODE%"=="release" set "MODE=release" & set "TYPE=Release"
if not defined TYPE (
    echo Usage: build.bat [dev^|release]
    exit /b 1
)

set "SRC=%ROOT%src"
set "OUT=%ROOT%builds\%MODE%"
set "WORK=%OUT%\cmake"
set "CPM_SOURCE_CACHE=%SRC%\.deps\cpm"
if not defined GD set "GD=D:\Games\Steam\steamapps\common\Geometry Dash"

for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
if not exist "%VS%\VC\Auxiliary\Build\vcvars64.bat" (
    echo Visual Studio Build Tools not found
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set VSLANG=1033

if not exist "%SRC%\.deps\geode\bin\6.2.0\Geode.lib" python "%SRC%\tools\make_lib.py" "%GD%\Geode.dll" "%SRC%\.deps\geode\bin\6.2.0" || exit /b 1
if not exist "%WORK%\build.ninja" cmake -S "%SRC%" -B "%WORK%" -G Ninja -DCMAKE_BUILD_TYPE=%TYPE% || exit /b 1
ninja -C "%WORK%" gdclip || exit /b 1
python "%SRC%\tools\check_imports.py" "%WORK%\blaze.gdclip.dll" "%GD%" || exit /b 1
python "%SRC%\tools\package.py" "%WORK%\blaze.gdclip.dll" "%OUT%\blaze.gdclip.geode" || exit /b 1
