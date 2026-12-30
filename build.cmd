@echo off
rem Needs Visual Studio with the C++ tools. Run it in the "x64 Native Tools Command Prompt".
cd /d "%~dp0"
if not exist out mkdir out
rc /nologo /fo out\app.res res\app.rc || exit /b 1
cl /nologo /W3 /O2 /MT /EHsc /utf-8 /std:c++20 /guard:cf /DNOMINMAX /DUNICODE /D_UNICODE src\MazeCenter.cpp /Foout\a.obj /Feout\MazeCenter.exe /link out\app.res /MANIFEST:NO /SUBSYSTEM:WINDOWS /DEPENDENTLOADFLAG:0x800 /DYNAMICBASE /guard:cf
