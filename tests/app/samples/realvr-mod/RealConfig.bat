@ECHO OFF
REM A made-up installer in the shape of R.E.A.L. VR's RealConfig.bat, for tests/app/test_realvr.mjs.
IF EXIST %pshell%.exe GOTO havepshell
IF EXIST RealRepo GOTO haverepo
:haverepo
IF EXIST FlatGame.exe GOTO installFLAT
IF EXIST Toy-Win*-Shipping.exe GOTO installTOY
IF EXIST Shade.exe IF EXIST Shade.dll GOTO installSHADE
IF EXIST Vk.exe GOTO installVK
ECHO ERROR: not a supported game
GOTO abort

:installFLAT
RealRepo\Helper "%base%FlatGame.exe"
COPY /Y "RealRepo\FLAT\Settings.xml" "%dst%Settings.xml"
COPY /Y RealRepo\FLAT\Saves.bat RealRepo
FOR /F "USEBACKQ" %%F IN ('launcher.exe') DO SET filesize=%%~zF
if %filesize% GTR 1048576 (
    COPY /Y RealRepo\FLAT\launcher.exe .
)
COPY /Y RealRepo\RealVR64.dll .
IF NOT EXIST RealVR.ini COPY /Y RealRepo\FLAT\RealVR.ini .
FOR /D /R %%D IN (RealRepo\*) DO IF /I NOT %%~nD==FLAT IF EXIST "%%D" RMDIR /S /Q "%%D"
GOTO finish

:installTOY
SET "dst=%loc%\Toy\Saved\Config\"
IF NOT EXIST "%dst%" GOTO neverrun
COPY /Y "RealRepo\TOY\Settings\GameUserSettings.ini" "%dst%"
COPY /Y RealRepo\RealVR64.dll dxgi.dll
FOR /D /R %%D IN (RealRepo\*) DO IF /I NOT %%~nD==TOY IF EXIST "%%D" RMDIR /S /Q "%%D"
GOTO finish

:installSHADE
COPY /Y RealRepo\RealVR64.dll dxgi.dll
XCOPY /E /I /Q /Y RealRepo\SHADE\reshade .
IF NOT EXIST RealVR.ini COPY /Y RealRepo\RealVR.ini .
FOR /D /R %%D IN (RealRepo\*) DO IF /I NOT %%~nD==SHADE IF EXIST "%%D" RMDIR /S /Q "%%D"
GOTO finish

:installVK
COPY /Y RealRepo\VK\* "%prog%"
COPY /Y RealRepo\RealVR64.dll "%prog%"
GOTO finish

:neverrun
:abort
:finish
