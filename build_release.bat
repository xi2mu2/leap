@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul

echo ========================================
echo leap Release build and package
echo ========================================

set "QT_DIR=C:\Qt\6.5.3\mingw_64"
set "MINGW_DIR=C:\Qt\Tools\mingw1120_64"
set "PROJECT_DIR=%~dp0"
set "PROJECT_DIR=%PROJECT_DIR:~0,-1%"

rem ================ 版本号：唯一来源是根目录 VERSION.txt ================
rem 不再在这里手写版本号。leap.rc / LeapVersion.h / 包名 / 安装包名 / manifest
rem 全部从 VERSION.txt 派生，彻底消灭版本漂移。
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
rem 去掉首尾空白（编辑器很容易留下一个尾随空格）
for /f "tokens=* delims= " %%v in ("%APP_VERSION%") do set "APP_VERSION=%%v"
echo %APP_VERSION%| findstr /r "^[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$" >nul
if errorlevel 1 (
    echo ERROR: VERSION.txt must contain 主.次.修订, e.g. 2.16.2
    echo        got: "%APP_VERSION%"
    echo        Check for a BOM, extra lines or trailing spaces.
    exit /b 1
)
echo Version: %APP_VERSION%
set "BUILD_DIR=%PROJECT_DIR%\build\release"
set "DIST_ROOT=%PROJECT_DIR%\release"
set "PACKAGE_NAME=leap-v%APP_VERSION%-win64"
set "PACKAGE_DIR=%DIST_ROOT%\%PACKAGE_NAME%"
set "ZIP_PATH=%DIST_ROOT%\%PACKAGE_NAME%.zip"
set "PATH=%QT_DIR%\bin;%MINGW_DIR%\bin;%PATH%"
set "QT_PLUGIN_PATH=%QT_DIR%\plugins"

rem ISCC：优先用用户级安装，其次 Program Files (x86)
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"

if not exist "%QT_DIR%\bin\windeployqt.exe" (
    echo ERROR: windeployqt not found: "%QT_DIR%\bin\windeployqt.exe"
    exit /b 1
)

if not exist "%QT_DIR%\bin\qtpaths.exe" (
    echo ERROR: qtpaths not found: "%QT_DIR%\bin\qtpaths.exe"
    exit /b 1
)

if not exist "%QT_DIR%\plugins\platforms\qwindows.dll" (
    echo ERROR: Qt platform plugin not found: "%QT_DIR%\plugins\platforms\qwindows.dll"
    exit /b 1
)

where cmake >nul 2>nul
if errorlevel 1 (
    echo ERROR: cmake was not found in PATH.
    exit /b 1
)

if exist "%BUILD_DIR%\leap.exe" (
    tasklist /FI "IMAGENAME eq leap.exe" 2>nul | find /I "leap.exe" >nul
    if not errorlevel 1 (
        echo ERROR: leap.exe is running. Close it before packaging.
        exit /b 1
    )
)

echo [1/7] Configure Release build...
cmake -S "%PROJECT_DIR%" -B "%BUILD_DIR%" -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_DIR%"
if errorlevel 1 exit /b 1

echo [2/7] Build executables...
cmake --build "%BUILD_DIR%" --target leap leap_formula_renderer leap_find_replace_plugin -j %NUMBER_OF_PROCESSORS%
if errorlevel 1 exit /b 1

echo [3/7] Prepare package directory...
if exist "%PACKAGE_DIR%" rd /s /q "%PACKAGE_DIR%"
if exist "%ZIP_PATH%" del /f /q "%ZIP_PATH%"
mkdir "%PACKAGE_DIR%"

copy /y "%BUILD_DIR%\leap.exe" "%PACKAGE_DIR%\" >nul
if exist "%PROJECT_DIR%\LICENSE" copy /y "%PROJECT_DIR%\LICENSE" "%PACKAGE_DIR%\" >nul
if exist "%PROJECT_DIR%\THIRD-PARTY-LICENSES.md" copy /y "%PROJECT_DIR%\THIRD-PARTY-LICENSES.md" "%PACKAGE_DIR%\" >nul
if exist "%PROJECT_DIR%\font\OFL.txt" copy /y "%PROJECT_DIR%\font\OFL.txt" "%PACKAGE_DIR%\OFL-JiangChengYuanTi.txt" >nul
if exist "%PROJECT_DIR%\leap.ico" copy /y "%PROJECT_DIR%\leap.ico" "%PACKAGE_DIR%\" >nul

rem 插件目录：leap 启动时扫描 <exe 目录>\plugins，用户把插件 dll 连同目录一起拷进来。
rem 安装包用 recursesubdirs 整目录复制，所以这里建好就会一起带进去。
mkdir "%PACKAGE_DIR%\plugins"
if exist "%PROJECT_DIR%\docs\PLUGINS.md" (
    copy /y "%PROJECT_DIR%\docs\PLUGINS.md" "%PACKAGE_DIR%\plugins\README.md" >nul
)
echo 把插件文件夹（内含 dll）拷到此处，重启 leap 后生效。> "%PACKAGE_DIR%\plugins\安装说明.txt"

if exist "%BUILD_DIR%\plugins\find_replace\leap_find_replace_plugin.dll" (
    mkdir "%PACKAGE_DIR%\plugins\find_replace"
    copy /y "%BUILD_DIR%\plugins\find_replace\leap_find_replace_plugin.dll" "%PACKAGE_DIR%\plugins\find_replace\" >nul
    if exist "%PROJECT_DIR%\plugins\find_replace\README.md" copy /y "%PROJECT_DIR%\plugins\find_replace\README.md" "%PACKAGE_DIR%\plugins\find_replace\" >nul
)

echo [4/7] Deploy Qt runtime...
"%QT_DIR%\bin\windeployqt.exe" --no-translations --qtpaths "%QT_DIR%\bin\qtpaths.exe" "%PACKAGE_DIR%\leap.exe"
if errorlevel 1 exit /b 1

if exist "%MINGW_DIR%\bin\libgcc_s_seh-1.dll" copy /y "%MINGW_DIR%\bin\libgcc_s_seh-1.dll" "%PACKAGE_DIR%\" >nul
if exist "%MINGW_DIR%\bin\libstdc++-6.dll" copy /y "%MINGW_DIR%\bin\libstdc++-6.dll" "%PACKAGE_DIR%\" >nul
if exist "%MINGW_DIR%\bin\libwinpthread-1.dll" copy /y "%MINGW_DIR%\bin\libwinpthread-1.dll" "%PACKAGE_DIR%\" >nul

echo [5/7] Pre-render formula cheatsheet...
rem 公式对照表图片由 leap_formula_renderer 生成，输出到工作目录下的 formula_cheatsheet\
rem 这里在包目录内运行，图片直接落在 leap.exe 旁边；渲染器本身不随包发布。
if exist "%BUILD_DIR%\leap_formula_renderer.exe" (
    copy /y "%BUILD_DIR%\leap_formula_renderer.exe" "%PACKAGE_DIR%\" >nul
    pushd "%PACKAGE_DIR%"
    leap_formula_renderer.exe >nul 2>nul
    popd
    del /f /q "%PACKAGE_DIR%\leap_formula_renderer.exe" >nul 2>nul
) else (
    echo WARNING: leap_formula_renderer.exe not built, formula cheatsheet will be missing
)

echo [6/7] Create zip package and installer...
powershell -NoProfile -ExecutionPolicy Bypass -Command "Compress-Archive -Path '%PACKAGE_DIR%\*' -DestinationPath '%ZIP_PATH%' -Force"
if errorlevel 1 exit /b 1

rem ---------- 安装向导素材必须按当前版本重画 ----------
rem 左侧横幅上印着 "v<版本>"，素材一旦沿用上一版的图，安装包就会
rem 出现"2.19.6 的包、2.18.6 的横幅"这种版本漂移。所以在编译 ISCC 前重画。
if exist "%PROJECT_DIR%\installer\make_assets.py" (
    echo Regenerating installer artwork for v%APP_VERSION% ...
    rem 需要一个带 Pillow 的 Python。按顺序试候选，第一个能 import PIL 的胜出。
    rem 注意不能直接用 WindowsApps 里的 python.exe 存根，它没有装 Pillow。
    set "PYEXE="
    call :pick_python "%LOCALAPPDATA%\Python\pythoncore-3.14-64\python.exe"
    if not defined PYEXE for /d %%d in ("%LOCALAPPDATA%\Python\pythoncore-*-64") do call :pick_python "%%~d\python.exe"
    if not defined PYEXE for /d %%d in ("%LOCALAPPDATA%\Programs\Python\Python3*") do call :pick_python "%%~d\python.exe"
    if not defined PYEXE for /d %%d in ("%ProgramFiles%\Python3*") do call :pick_python "%%~d\python.exe"
    if not defined PYEXE for /f "delims=" %%p in ('where python.exe 2^>nul') do call :pick_python "%%p"
    if defined PYEXE (
        rem 块内必须用延迟展开，否则 %PYEXE% 在解析时就已被替换成空串
        "!PYEXE!" "%PROJECT_DIR%\installer\make_assets.py"
        if errorlevel 1 (
            echo ERROR: installer artwork generation failed.
            exit /b 1
        )
    ) else (
        echo WARNING: no Python with Pillow found; installer artwork keeps the previous version number.
    )
)

if exist "%ISCC%" (
    "%ISCC%" /DAppVersion=%APP_VERSION% "%PROJECT_DIR%\installer\leap.iss"
    if errorlevel 1 (
        echo ERROR: Inno Setup compilation failed.
        exit /b 1
    )
) else (
    echo WARNING: ISCC.exe not found, skipped installer. Install Inno Setup 6:
    echo          winget install JRSoftware.InnoSetup
)

rem ================ [7/7] 生成并签名更新清单 ================
rem latest.json 是客户端「检查更新」唯一读取的文件。它必须包含每个产物
rem 的真实大小与真实 SHA-256（客户端拿不到哈希就拒绝下载），并由
rem release-key 私钥签名（客户端用内置公钥验签，验不过就不允许自动安装）。
rem
rem 私钥只在本机 .release-key\ 下，且已在 .gitignore 里。没有私钥时这里
rem 只生成不签名的清单并给出警告 —— 发布前必须补签名，否则新版本对
rem 所有老客户端都只会提示「未验证签名，请手动下载」。
echo [7/7] Generate and sign update manifest...
rem 优先用 release\notes-v<版本>.md（同时也是 GitHub Release 的正文）；
rem 没有就写一份占位说明，保证 manifest 的 notes 字段不为空。
set "NOTES_SRC=%DIST_ROOT%\notes-v%APP_VERSION%.md"
set "NOTES_FILE=%TEMP%\leap-release-notes-%RANDOM%.md"
if exist "%NOTES_SRC%" (
    copy /y "%NOTES_SRC%" "%NOTES_FILE%" >nul
    echo Release notes: %NOTES_SRC%
) else (
    (
        echo leap v%APP_VERSION%
        echo.
        echo 请在此处填写本次发布的改动说明（可用 Markdown 列表）。
    ) > "%NOTES_FILE%"
    echo Release notes: generated placeholder
)

set "INSTALLER_PATH=%DIST_ROOT%\leap-%APP_VERSION%-setup.exe"
set "MANIFEST_ARGS=-Version %APP_VERSION% -OutFile "%DIST_ROOT%\latest.json" -Portable "%ZIP_PATH%" -NotesFile "%NOTES_FILE%""
if exist "%INSTALLER_PATH%" set "MANIFEST_ARGS=%MANIFEST_ARGS% -Installer "%INSTALLER_PATH%""
rem 网盘手动下载入口：release\netdisk-v<版本>.json，存在才写进清单的 netdisk 字段。
rem 必须在签名前读入：签名覆盖 latest.json 的原始字节，生成后再改清单会让客户端验签一律失败。
set "NETDISK_FILE=%DIST_ROOT%\netdisk-v%APP_VERSION%.json"
if exist "%NETDISK_FILE%" set "MANIFEST_ARGS=%MANIFEST_ARGS% -NetdiskFile "%NETDISK_FILE%""

powershell -NoProfile -ExecutionPolicy Bypass -File "%PROJECT_DIR%\tools\gen_manifest.ps1" %MANIFEST_ARGS%
if errorlevel 1 (
    echo WARNING: manifest generation failed. Publish latest.json manually,
    echo          otherwise clients cannot see this release.
) else (
    echo Manifest:   %DIST_ROOT%\latest.json
    if exist "%DIST_ROOT%\latest.json.sig" (
        echo Signature:  %DIST_ROOT%\latest.json.sig
    ) else (
        echo WARNING: latest.json was NOT signed. Run tools\gen_signing_key.ps1
        echo          once, then re-run this step, or clients will refuse
        echo          automatic installation of this release.
    )
)
del /f /q "%NOTES_FILE%" >nul 2>nul

echo ========================================
echo Done.
echo Package directory: %PACKAGE_DIR%
echo Zip package:       %ZIP_PATH%
if exist "%DIST_ROOT%\leap-%APP_VERSION%-setup.exe" echo Installer:          %DIST_ROOT%\leap-%APP_VERSION%-setup.exe
if exist "%DIST_ROOT%\latest.json" echo Manifest:           %DIST_ROOT%\latest.json
echo ========================================
echo Reminder: upload the zip, the setup.exe, latest.json AND latest.json.sig
echo           to the GitHub release for tag v%APP_VERSION%
echo ========================================
endlocal
exit /b 0

rem ---------- 子程序：挑一个能 import PIL 的 Python ----------
rem %1 = 候选解释器路径。找到可用的就在 PYEXE 里记下（只认第一次）。
:pick_python
if defined PYEXE goto :eof
if not exist "%~1" goto :eof
"%~1" -c "import PIL" >nul 2>nul
if errorlevel 1 goto :eof
set "PYEXE=%~1"
goto :eof
