@echo off
setlocal
set "dest=%~f1"
if not defined dest set "dest=%~dp0..\..\build"
pushd "%~dp0"
if not exist "%dest%" mkdir "%dest%"
"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /codepage:65001 /optimize+ /lib:"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\WPF" /r:WindowsBase.dll,PresentationCore.dll,System.Web.Extensions.dll /resource:BlenderPart.py,BlenderPart.py /target:winexe /out:"%dest%\ModStudio.exe" *.cs
set result=%errorlevel%
popd
exit /b %result%
