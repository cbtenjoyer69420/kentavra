@echo off
setlocal
if "%~1"=="" (
    echo Pass your TNOVA folder as the first argument.
    exit /b 2
)
set "game=%~f1"
set "input=%~f2"
pushd "%~dp0..\..\.."
if not exist build mkdir build
"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /codepage:65001 /optimize+ /lib:"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\WPF" /r:WindowsBase.dll,PresentationCore.dll,System.Web.Extensions.dll /resource:tools/modstudio/BlenderPart.py,BlenderPart.py /main:Check /out:build\studio-test.exe tools\modstudio\*.cs tools\modstudio\tests\Check.cs
if not errorlevel 1 build\studio-test.exe "%game%" build\studio-check "%input%"
set result=%errorlevel%
popd
exit /b %result%
