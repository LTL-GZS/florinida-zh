param()
$ErrorActionPreference='Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install Visual Studio C++ x64 build tools with a Windows SDK.' }
    $env:TKFR_VCVARS = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    New-Item -Type Directory -Force out | Out-Null
    cmd /d /c 'call "%TKFR_VCVARS%" >nul && renderer\build.cmd'
    if ($LASTEXITCODE) { throw 'HUD build failed.' }
    cmd /d /c 'call "%TKFR_VCVARS%" >nul && cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /MT /DUNICODE /D_UNICODE /utf-8 /LD radio.cpp gps.cpp patrol.cpp i18n\zh.cpp /Foout\ /link /Brepro /OUT:"out\Florinida FR.dll" user32.lib gdi32.lib xinput9_1_0.lib'
    if ($LASTEXITCODE) { throw 'C++ build failed.' }
    # Catch paths introduced by compiler diagnostics before creating a release.
    $byteText=[Text.Encoding]::GetEncoding(28591)
    foreach($binary in 'out\Florinida FR.dll','out\FlorinidaHud.renderer') {
        $image=$byteText.GetString([IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $binary)))
        foreach($root in $PSScriptRoot,[Environment]::GetFolderPath('UserProfile')) {
            if(!$root){continue}
            foreach($encoding in [Text.Encoding]::UTF8,[Text.Encoding]::Unicode) {
                $needle=$byteText.GetString($encoding.GetBytes($root))
                if($image.IndexOf($needle,[StringComparison]::OrdinalIgnoreCase) -ge 0){throw "Local build path embedded in $binary."}
            }
        }
    }
    & (Join-Path $PSScriptRoot 'New-FlorinidaFRPackage.ps1')
    & (Join-Path $PSScriptRoot 'setup/build.ps1')
} finally { Pop-Location }


