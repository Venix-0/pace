@echo off
title Pace - build from source and compare
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0pace-build.ps1" %*
pause
