@echo off
rem Start the original 8-bit demo after resetting its Git-backed hardware state.
setlocal

set "ROOT=%~dp0"
cd /d "%ROOT%"

echo Git-RAM interactive sprite setup
echo.
echo WARNING: Power-on resets cpu.bin, ram.bin, vram.bin, disk.bin, and io.bin
echo on origin/hw-bus. Any existing program, disk contents, and display state are erased.
choice /C YN /M "Continue with reset and start the interactive move_sprite demo"
if errorlevel 2 goto cancelled

python --version >nul 2>&1
if errorlevel 1 (
    echo ERROR: Python was not found on PATH.
    goto failed
)

cargo --version >nul 2>&1
if errorlevel 1 (
    echo ERROR: Cargo was not found on PATH. Install Rust and restart this script.
    goto failed
)

echo.
echo Powering on the Git motherboard...
python tools\power_on.py
if errorlevel 1 goto failed

echo.
echo Assembling and flashing move_sprite.asm...
python tools\asm.py programs\move_sprite.asm --flash
if errorlevel 1 goto failed

echo.
echo Starting the CPU, keyboard, and local GPU website...
start "Git-RAM CPU" /D "%ROOT%bus" cmd.exe /k "cargo run -- --batch-cycles 64"
start "Git-RAM Keyboard" /D "%ROOT%" cmd.exe /k "python io\keyboard.py"
start "Git-RAM GPU Website" /D "%ROOT%" cmd.exe /k "python -m http.server 8765 --directory gpu"

timeout /t 2 /nobreak >nul
start "" "http://127.0.0.1:8765/?live=1"

echo.
echo Started. Focus the Git-RAM Keyboard window and press W, A, S, or D.
echo Stop each running component with Ctrl+C in its own terminal window.
exit /b 0

:cancelled
echo Cancelled; no bus changes were made.
exit /b 1

:failed
echo.
echo Setup failed. Read the error above; already completed bus writes are not rolled back.
pause
exit /b 1
