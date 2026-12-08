@echo off
chcp 65001 >nul
echo ========================================
echo   GenshinElementReaction - Build
echo ========================================

:: Set up the Emscripten toolchain
set PATH=D:\emsdk\upstream\bin;D:\emsdk\upstream\emscripten;D:\emsdk\node\22.16.0_64bit\bin;D:\emsdk\python\3.13.3_64bit;%PATH%

:: ===== Always wipe the build cache so rule/struct changes never get stale objects =====
if exist build\ (
    echo [Cleanup] Removing old build directory...
    rmdir /S /Q build 2>nul
)

echo [1/3] Configuring CMake...
emcmake cmake -B build -DCMAKE_BUILD_TYPE=Release
if %errorlevel% neq 0 goto :error

echo [2/3] Compiling C++ to WASM...
cmake --build build
if %errorlevel% neq 0 goto :error

echo [3/3] Compiling TypeScript...
esbuild web\main.ts --bundle --outfile=dist\main.js --format=esm
if %errorlevel% neq 0 goto :error
esbuild web\editor.ts --bundle --outfile=dist\editor.js --format=esm
if %errorlevel% neq 0 goto :error

echo ========================================
echo   Build OK. Run serve.bat to start the game.
echo ========================================
pause
exit /b 0

:error
echo ========================================
echo   BUILD FAILED. Check the messages above.
echo ========================================
pause
exit /b 1
