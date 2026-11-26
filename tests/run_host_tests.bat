@echo off
where g++ >nul 2>&1 || (echo Install a C++17 compiler such as MinGW g++ first. & exit /b 1)
g++ -std=c++17 "%~dp0radio_core_test.cc" -o "%TEMP%\studio_radio_test.exe" || exit /b 1
"%TEMP%\studio_radio_test.exe" || exit /b 1
g++ -std=c++17 "%~dp0stability_core_test.cc" "%~dp0..\sequencer.cpp" "%~dp0..\scale.cpp" -o "%TEMP%\studio_stability_test.exe" || exit /b 1
"%TEMP%\studio_stability_test.exe"
if errorlevel 1 exit /b 1
g++ -std=c++17 "%~dp0workstation_core_test.cc" "%~dp0..\sequencer.cpp" -o "%TEMP%\studio_workstation_test.exe" || exit /b 1
"%TEMP%\studio_workstation_test.exe"
