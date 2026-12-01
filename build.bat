@echo off
setlocal
where powershell >nul 2>nul
if errorlevel 1 (
  echo PowerShell was not found. It ships with Windows, so check that it is not blocked.
  pause
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
exit /b %errorlevel%
