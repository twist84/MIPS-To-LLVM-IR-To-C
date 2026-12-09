@echo off
setlocal EnableExtensions DisableDelayedExpansion
if "%~1"=="" goto :usage
if not "%~2"=="" goto :usage
cmake "-DEVIDENCE=%~f1" -P "%~dp0archive_ps2_evidence.cmake"
exit /b %ERRORLEVEL%

:usage
echo Usage: archive_ps2_evidence.bat EVIDENCE_DIRECTORY
echo Writes a fresh sibling EVIDENCE_DIRECTORY.zip and prints its SHA-256.
exit /b 2
