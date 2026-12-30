@echo off
setlocal

title BINGO v2 - Windows Update and Test

set "EXPECTED_BRANCH=v2"
set "EXPECTED_REMOTE_URL=git@github.com:Ajays1210/BINGO.git"

echo.
echo ========================================
echo       BINGO v2 - WINDOWS UPDATE
echo ========================================
echo.

git rev-parse --is-inside-work-tree >nul 2>&1
if errorlevel 1 (
    echo ERROR: This is not a Git repository.
    goto :failure
)

for /f "delims=" %%B in ('git branch --show-current') do set "CURRENT_BRANCH=%%B"

if not "%CURRENT_BRANCH%"=="%EXPECTED_BRANCH%" (
    echo ERROR: Expected branch %EXPECTED_BRANCH%.
    echo Current branch: %CURRENT_BRANCH%
    goto :failure
)

echo Current branch: %CURRENT_BRANCH%
echo.

echo Checking origin remote...

for /f "delims=" %%R in ('git remote get-url origin 2^>nul') do set "REMOTE_URL=%%R"

if not "%REMOTE_URL%"=="%EXPECTED_REMOTE_URL%" (
    echo ERROR: Unexpected origin remote.
    echo Expected: %EXPECTED_REMOTE_URL%
    echo Found: %REMOTE_URL%
    goto :failure
)

echo Origin remote verified.
echo.

echo Checking for local changes...

set "HAS_CHANGES="

for /f "delims=" %%S in ('git status --porcelain') do set "HAS_CHANGES=1"

if defined HAS_CHANGES (
    echo ERROR: Local changes or untracked files detected.
    echo Commit, stash, or remove them before updating.
    git status --short
    goto :failure
)

echo Working tree is clean.
echo.

echo Checking CMake availability...

where cmake >nul 2>&1
if not errorlevel 1 goto :cmake_search_done

rem Fall back to CLion's bundled CMake. Set CLION_CMAKE_BIN to use another one.
rem Keep these lines outside parentheses: cmd expands %VAR% for a whole
rem block before running it, so a value set inside would be seen as empty.
if not defined CLION_CMAKE_BIN set "CLION_CMAKE_BIN=E:\Applications\JetBrains\CLion\bin\cmake\win\x64\bin"
if exist "%CLION_CMAKE_BIN%\cmake.exe" set "PATH=%CLION_CMAKE_BIN%;%PATH%"

:cmake_search_done
where cmake >nul 2>&1
if errorlevel 1 (
    echo ERROR: CMake was not found.
    goto :failure
)

where ctest >nul 2>&1
if errorlevel 1 (
    echo ERROR: CTest was not found.
    goto :failure
)

if not exist "cmake-build-debug\CMakeCache.txt" (
    echo ERROR: cmake-build-debug is not configured.
    echo Open the project in CLion and configure it first.
    goto :failure
)

echo.
echo Updating from origin/%EXPECTED_BRANCH%...

git pull --ff-only origin %EXPECTED_BRANCH%

if errorlevel 1 (
    echo ERROR: Git update failed.
    goto :failure
)

echo.
echo ========================================
echo       BUILDING BINGO
echo ========================================

cmake --build cmake-build-debug --parallel

if errorlevel 1 (
    echo ERROR: Build failed.
    goto :failure
)

echo.
echo ========================================
echo       RUNNING ALL TESTS
echo ========================================

ctest --test-dir cmake-build-debug --output-on-failure --parallel 1

if errorlevel 1 (
    echo ERROR: One or more tests failed.
    goto :failure
)

echo.
echo ========================================
echo       UPDATE AND TEST SUCCESSFUL
echo ========================================

git log -1 --oneline
git status -sb

echo.
pause
exit /b 0

:failure
echo.
echo ========================================
echo       UPDATE FAILED
echo ========================================
echo.
pause
exit /b 1
