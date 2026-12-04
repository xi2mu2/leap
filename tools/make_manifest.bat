@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul

rem ============================================================
rem 只重新生成并签名 release\latest.json，不重新构建任何二进制。
rem
rem 为什么需要这个脚本：
rem   网盘分享链接必须先有安装包、再上传、才能拿到，所以它天然
rem   晚于构建。而 netdisk 字段必须写进「签名之前」的清单里。
rem   签名只覆盖 latest.json 的字节，不影响 exe/zip，因此产物
rem   不变时可以随时重跑本脚本补写、重新签名，结果与构建时
rem   一次性生成完全等价。
rem
rem 用法：
rem   1. 先跑 build_release.bat 得到安装包
rem   2. 把安装包传到网盘，拿到分享链接
rem   3. 写 release\netdisk-v<版本>.json  {"url":"...","pwd":"..."}
rem   4. 跑本脚本
rem   5. 再跑 release_upload.ps1 上传
rem ============================================================

echo ========================================
echo leap: regenerate and sign update manifest only
echo ========================================

for %%I in ("%~dp0..") do set "PROJECT_DIR=%%~fI"
set "DIST_ROOT=%PROJECT_DIR%\release"

if not exist "%PROJECT_DIR%\VERSION.txt" (
    echo ERROR: VERSION.txt not found: "%PROJECT_DIR%\VERSION.txt"
    exit /b 1
)
set "APP_VERSION="
for /f "usebackq delims=" %%v in ("%PROJECT_DIR%\VERSION.txt") do (
    if not defined APP_VERSION set "APP_VERSION=%%v"
)
if not defined APP_VERSION (
    echo ERROR: VERSION.txt is empty.
    exit /b 1
)
for /f "tokens=* delims= " %%v in ("%APP_VERSION%") do set "APP_VERSION=%%v"
echo %APP_VERSION%| findstr /r "^[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$" >nul
if errorlevel 1 (
    echo ERROR: VERSION.txt must contain major.minor.patch, got: "%APP_VERSION%"
    exit /b 1
)
echo Version: %APP_VERSION%

set "PACKAGE_NAME=leap-v%APP_VERSION%-win64"
set "ZIP_PATH=%DIST_ROOT%\%PACKAGE_NAME%.zip"
set "INSTALLER_PATH=%DIST_ROOT%\leap-%APP_VERSION%-setup.exe"

if not exist "%ZIP_PATH%" (
    echo ERROR: portable zip not found: "%ZIP_PATH%"
    echo        Run build_release.bat first.
    exit /b 1
)

rem 更新说明：优先 release\notes-v<版本>.md，没有就沿用现有清单里的，再没有才占位。
set "NOTES_SRC=%DIST_ROOT%\notes-v%APP_VERSION%.md"
set "NOTES_FILE=%TEMP%\leap-release-notes-%RANDOM%.md"
if exist "%NOTES_SRC%" (
    copy /y "%NOTES_SRC%" "%NOTES_FILE%" >nul
    echo Release notes: %NOTES_SRC%
) else (
    (
        echo leap v%APP_VERSION%
    ) > "%NOTES_FILE%"
    echo Release notes: placeholder
)

set "MANIFEST_ARGS=-Version %APP_VERSION% -OutFile "%DIST_ROOT%\latest.json" -Portable "%ZIP_PATH%" -NotesFile "%NOTES_FILE%""
if exist "%INSTALLER_PATH%" set "MANIFEST_ARGS=%MANIFEST_ARGS% -Installer "%INSTALLER_PATH%""

rem 网盘入口：release\netdisk-v<版本>.json 存在才写进清单顶层 netdisk 字段。
set "NETDISK_FILE=%DIST_ROOT%\netdisk-v%APP_VERSION%.json"
if exist "%NETDISK_FILE%" (
    set "MANIFEST_ARGS=%MANIFEST_ARGS% -NetdiskFile "%NETDISK_FILE%""
    echo Netdisk entry: %NETDISK_FILE%
) else (
    echo Netdisk entry: none, omit netdisk field
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%PROJECT_DIR%\tools\gen_manifest.ps1" %MANIFEST_ARGS%
set "MANIFEST_RC=%ERRORLEVEL%"
del /f /q "%NOTES_FILE%" >nul 2>nul
if not "%MANIFEST_RC%"=="0" (
    echo ERROR: manifest generation failed.
    exit /b 1
)

echo ========================================
echo Done.
echo Manifest:   %DIST_ROOT%\latest.json
if exist "%DIST_ROOT%\latest.json.sig" (
    echo Signature:  %DIST_ROOT%\latest.json.sig
) else (
    echo WARNING: latest.json was NOT signed. Clients will refuse automatic
    echo          installation of this release.
)
echo ========================================
echo Next: re-run release_upload.ps1 to upload the refreshed latest.json
echo       and latest.json.sig. Use -Force if the release already exists.
echo ========================================
endlocal