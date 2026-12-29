@echo off
title Pace - uninstall
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0pace-setup.ps1" -Uninstall %*
pause
