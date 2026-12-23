@echo off
setlocal
set "OTA_SCRIPT=%~dp0ota_upload.py"
set "OTA_EIDE_PYTHON=%USERPROFILE%\.eide\bin\python36\python3.exe"

if exist "%OTA_EIDE_PYTHON%" goto eide_python
py -3 --version >nul 2>&1
if not errorlevel 1 goto python_launcher
python -c "import sys; sys.exit(sys.version_info < (3, 6))" >nul 2>&1
if not errorlevel 1 goto path_python

>&2 echo Python 3.6 or newer is required. Install Python 3 or restore the EIDE Python runtime.
exit /b 1

:eide_python
"%OTA_EIDE_PYTHON%" -B "%OTA_SCRIPT%" %*
exit /b %errorlevel%

:python_launcher
py -3 -B "%OTA_SCRIPT%" %*
exit /b %errorlevel%

:path_python
python -B "%OTA_SCRIPT%" %*
exit /b %errorlevel%
