@echo off
setlocal
call "%~dp0ModStudio\Build.cmd" "%~dp0."
if errorlevel 1 (
    echo Build failed. Check that 64-bit .NET Framework 4 is installed.
    pause
    exit /b 1
)
echo Built ModStudio.exe alongside tnfree.exe.
