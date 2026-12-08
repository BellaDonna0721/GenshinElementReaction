@echo off
chcp 65001 >nul
echo ========================================
echo   GenshinElementReaction - Dev Server
echo ========================================
echo.
echo   Open in browser: http://localhost:3000/web/index.html
echo   Press Ctrl+C to stop the server
echo ========================================
echo.

:: Custom HTTP server (forces no-cache so Edge never serves a stale wasm/js build)
python serve.py 3000

pause
