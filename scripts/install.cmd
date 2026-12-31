@echo off
rem install.cmd - runs install.ps1 without changing the system execution policy.
rem Usage: scripts\install.cmd [-AddToPath] [-Uninstall] [-DryRun] ... (see install.ps1)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
exit /b %ERRORLEVEL%
