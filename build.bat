@echo off
cd /d "%~dp0"
g++ -std=c++20 -O2 -s -mwindows -municode -static-libgcc -static-libstdc++ src\main.cpp -o AiQuotaBar.exe -ld2d1 -ldwrite -lwindowscodecs -lole32 -lcomdlg32 -lwinmm -lwinhttp -lpsapi -lshell32 -ladvapi32 -lgdi32 -luser32
if %ERRORLEVEL% NEQ 0 (
  echo Build failed!
  exit /b 1
)
echo Built AiQuotaBar.exe successfully!
