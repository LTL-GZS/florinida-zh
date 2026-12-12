@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"
echo ============================================
echo  Florinida FR 汉化：同步上游并重新打包
echo ============================================
echo.

where git >nul 2>nul || (echo [错误] 找不到 git，请先安装 Git for Windows。 & pause & exit /b 1)
where python >nul 2>nul || (echo [错误] 找不到 python，脚本需要 Python 3。 & pause & exit /b 1)

echo [1/6] 保存当前汉化层与脚本
if not exist ".zh-backup" mkdir ".zh-backup"
robocopy "i18n" ".zh-backup\i18n" /E /NFL /NDL /NJH /NJS /NP >nul
robocopy "scripts" ".zh-backup\scripts" /E /NFL /NDL /NJH /NJS /NP >nul
copy /y "README.zh-CN.md" ".zh-backup\README.zh-CN.md" >nul
copy /y "一键汉化更新.bat" ".zh-backup\一键汉化更新.bat" >nul
copy /y "New-FlorinidaFRPackage.ps1" ".zh-backup\New-FlorinidaFRPackage.ps1" >nul
copy /y "build.ps1" ".zh-backup\build.ps1" >nul
if errorlevel 8 (echo [错误] 备份失败。 & pause & exit /b 1)

echo [2/6] 拉取上游最新代码
git fetch --depth 1 origin main || (echo [错误] 拉取上游失败，请检查网络。 & pause & exit /b 1)
git checkout -f -B main FETCH_HEAD || (echo [错误] 切换到上游版本失败。 & pause & exit /b 1)

echo [3/6] 恢复汉化层与脚本
robocopy ".zh-backup\i18n" "i18n" /E /NFL /NDL /NJH /NJS /NP >nul
robocopy ".zh-backup\scripts" "scripts" /E /NFL /NDL /NJH /NJS /NP >nul
copy /y ".zh-backup\README.zh-CN.md" "README.zh-CN.md" >nul
copy /y ".zh-backup\一键汉化更新.bat" "一键汉化更新.bat" >nul
copy /y ".zh-backup\New-FlorinidaFRPackage.ps1" "New-FlorinidaFRPackage.ps1" >nul
copy /y ".zh-backup\build.ps1" "build.ps1" >nul

echo [4/6] 重新抽取字符串并重放包装
python scripts\zh-extract.py || (echo [错误] 抽取失败。 & pause & exit /b 1)
python scripts\zh-gen.py --check || (echo [提示] 词库与表不同步，正在重新生成… & python scripts\zh-gen.py)
python scripts\zh-apply.py --apply || (echo [错误] 包装失败。 & pause & exit /b 1)

echo [5/6] 覆盖率自检
python scripts\zh-scan.py
if errorlevel 1 (
    echo.
    echo [提示] 上面列出的英文条目还没有中文，先补进 i18n\zh-CN.json 再重跑本脚本。
)

echo [6/6] 编译并打包
powershell -NoProfile -ExecutionPolicy Bypass -File "build.ps1" || (echo [错误] 编译失败，请看上面的报错。 & pause & exit /b 1)

echo.
echo 完成。成品在 out\ 目录：
echo   out\Florinida FR.dll
echo   out\FlorinidaHud.renderer
echo   out\Florinida FR.zip
echo.
pause