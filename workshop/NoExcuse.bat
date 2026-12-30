@echo off
title Pace - NoExcuse-FG
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0noexcuse.ps1" %*
pause
