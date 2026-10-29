@echo off
rem Double-click: turns every logs\*.txt.gz in this folder into a .txt file, writes the analysis
rem into analysis\ and opens the report.
title Sentinel AI - extract logs
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\parse_logs.ps1" "%~dp0."
if errorlevel 1 (
  echo.
  echo Extraction failed, see the message above.
  pause
  exit /b 1
)
start "" explorer "%~dp0analysis"
start "" notepad "%~dp0analysis\_report.txt"
