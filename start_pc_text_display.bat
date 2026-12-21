@echo off
rem Initialize the experimental x86 PC, import a floppy, and open the text display.
setlocal

set "ROOT=%~dp0"
set "BOOT_IMAGE=%ROOT%other-files\144m\x86BOOT.img"
cd /d "%ROOT%."

echo Git-Bus PC text display setup
echo.
echo This will write commits to origin/hw-bus:
echo   - Reset pc-cpu.bin, pc-ram.bin, and pc-floppy.img
echo   - Overwrite the demo kernel sector in the sparse PC disk
echo   - Import the local x86BOOT.img and run 12000 x86 instructions
echo.
echo Existing PC state on this branch will be replaced. Git history is not deleted.
echo Stop any other emulator or process currently writing to origin/hw-bus first.
choice /C YN /M "Continue with fresh PC setup"
if errorlevel 2 goto cancelled

python --version >nul 2>&1
if errorlevel 1 (
    echo ERROR: Python was not found on PATH.
    goto failed
)

python -c "import tkinter" >nul 2>&1
if errorlevel 1 (
    echo ERROR: Tkinter is unavailable in the active Python installation.
    goto failed
)

if not exist "%BOOT_IMAGE%" (
    echo ERROR: Boot image not found: "%BOOT_IMAGE%"
    goto failed
)

echo.
echo Initializing the Git-backed PC...
python -m pc.run --repo . --branch hw-bus --init-boot-demo
if errorlevel 1 goto failed

echo.
echo Importing the local boot floppy...
python -m pc.run --repo . --branch hw-bus --import-floppy "%BOOT_IMAGE%"
if errorlevel 1 goto failed

echo.
echo Opening the native PC display window...
start "Git-Bus PC Display" /D "%ROOT%." cmd.exe /k "python -m pc.display --repo . --branch hw-bus"

echo.
echo Running the x86 PC for 12000 instructions...
python -m pc.run --repo . --branch hw-bus --steps 12000 --batch-size 1000
if errorlevel 1 goto failed

echo.
echo Finished. The display window shows the latest committed VGA text buffer.
echo This prototype currently demonstrates text output; it does not boot DOS or Windows.
pause
exit /b 0

:cancelled
echo Cancelled; no bus changes were made.
exit /b 1

:failed
echo.
echo Setup failed. Read the error above; earlier Git commits are not rolled back.
pause
exit /b 1
