@echo off
setlocal
cd /d "%~dp0.."

if not exist "tools\playtest_bot.local.json" (
    echo [ERROR] Missing tools\playtest_bot.local.json.
    echo Copy or edit tools\playtest_bot.local.json with your Discord Bot Token first.
    echo See docs\PLAYTEST_AUTOMATION.md for the 4-step setup.
    pause
    exit /b 1
)

python "tools\playtest_automation_bot.py" %*
if errorlevel 1 (
    echo.
    echo Bot exited with an error. Check logs\playtest_bot.log for details.
    pause
    exit /b 1
)
