@echo off
setlocal

cd /d "%~dp0"
title ESP32 C3 Cloud Server

set "PYTHON_EXE=D:\python\anaconda\python.exe"
if not exist "%PYTHON_EXE%" set "PYTHON_EXE=python"

echo Starting FastAPI server...
echo Workdir: %CD%
echo Python : %PYTHON_EXE%
echo URL    : http://127.0.0.1:8000
echo.

"%PYTHON_EXE%" -m uvicorn main:app --host 0.0.0.0 --port 8000

echo.
echo Server stopped or failed to start.
pause
