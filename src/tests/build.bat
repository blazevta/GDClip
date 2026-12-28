@echo off
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set HERE=%~dp0
set OUT=%~1
set NAME=%~2
shift & shift
set SRC=
:next
if "%~1"=="" goto go
set SRC=%SRC% "%HERE%..\core\%~1.cpp"
shift
goto next
:go
cl /nologo /MP4 /std:c++20 /O2 /EHsc /W3 /MD /D_CRT_SECURE_NO_WARNINGS "%HERE%%NAME%.cpp" %SRC% /Fo"%OUT%\\" /Fe"%OUT%\%NAME%.exe" /link mfplat.lib mf.lib mfreadwrite.lib mfuuid.lib wmcodecdspuuid.lib ole32.lib oleaut32.lib windowscodecs.lib user32.lib propsys.lib winhttp.lib windowsapp.lib gdiplus.lib ws2_32.lib advapi32.lib
