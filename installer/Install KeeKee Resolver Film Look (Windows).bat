@echo off
rem KeeKee Resolver Film Look installer — double-click to install
rem KeeKeeResolverFilmLook.ofx.bundle (next to this script) into the
rem system-wide OpenFX plugin folder. Self-elevates to admin.

net session >nul 2>&1
if %errorLevel% neq 0 (
    echo Requesting administrator access...
    powershell -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "SRC=%~dp0KeeKeeResolverFilmLook.ofx.bundle"
set "DST=C:\Program Files\Common Files\OFX\Plugins\KeeKeeResolverFilmLook.ofx.bundle"

if not exist "%SRC%" (
    echo KeeKeeResolverFilmLook.ofx.bundle not found next to this script.
    pause
    exit /b 1
)

if not exist "C:\Program Files\Common Files\OFX\Plugins" mkdir "C:\Program Files\Common Files\OFX\Plugins"
if exist "%DST%" rmdir /s /q "%DST%"
xcopy /E /I /Y "%SRC%" "%DST%" >nul

if exist "%DST%" (
    echo.
    echo Installed. Restart DaVinci Resolve, then find it under:
    echo   Color page - Effects - OpenFX - KeeKee - KeeKee Resolver Film Look
) else (
    echo Installation failed.
)
pause
