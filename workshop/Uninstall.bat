@echo off
title Pace - uninstall
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0source\installer\pace-setup.ps1" -Uninstall %*
pause
