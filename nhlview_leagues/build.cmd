@echo off
rem Builds version.dll (32-bit, like nhlviewng.exe) with Visual Studio 2022 / Build Tools ("Desktop development with C++").
setlocal
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" (echo vcvars32.bat not found: edit VCVARS in build.cmd & exit /b 1)
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
if not exist out mkdir out
cl /nologo /O1 /W4 /MT /GS- /LD nhlview_leagues.c /Foout\ /Feout\version.dll ^
   /link /DEF:version.def /DYNAMICBASE /NXCOMPAT kernel32.lib || exit /b 1
del out\version.exp out\version.lib 2>nul
echo built out\version.dll
