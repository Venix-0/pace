@echo off
title Pace - install
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0pace-setup.ps1" %*
pause
