# ビルドとテストをする。-Packageで配布用のフォルダーを、-Installerでインストーラーも作る。
param(
    [string]$QtDir = "$PSScriptRoot/out/Qt/6.8.3/msvc2022_64",
    [string]$InnoSetup, # ISCC.exeの場所。省くと、いつもの場所から探す
    [string]$OutDir = "$PSScriptRoot/out",
    [switch]$Package,
    [switch]$Installer
)
$ErrorActionPreference = 'Stop'
$previousPath = $env:Path
if (!(Test-Path -LiteralPath $QtDir)) { throw "Qt 6.8が見つかりません。-QtDirでmsvc2022_64のフォルダーを指定してください。($QtDir)" }
$QtDir = (Resolve-Path -LiteralPath $QtDir).Path
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
Push-Location -LiteralPath $PSScriptRoot
try {
    $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    if (Test-Path $vswhere) {
        $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vs) { $env:Path = "$vs/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin;$env:Path" }
    }
    $env:Path = "$QtDir/bin;$env:Path"
    cmake -S . -B "$OutDir/build" -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$QtDir"
    if ($LASTEXITCODE) { throw 'CMakeの設定に失敗しました。' }
    cmake --build "$OutDir/build" --config Release --parallel 4
    if ($LASTEXITCODE) { throw 'ビルドに失敗しました。' }
    ctest --test-dir "$OutDir/build" -C Release --parallel 4 --output-on-failure
    if ($LASTEXITCODE) { throw 'テストに失敗しました。' }
    if ($Package -or $Installer) {
        $app = "$OutDir/app"
        if (Test-Path -LiteralPath $app) { Remove-Item -LiteralPath $app -Recurse -Force }
        cmake --install "$OutDir/build" --config Release --prefix $app
        if ($LASTEXITCODE) { throw 'コピーに失敗しました。' }
        & "$QtDir/bin/windeployqt.exe" --release --no-translations --no-compiler-runtime --no-system-d3d-compiler --no-opengl-sw --skip-plugin-types generic,iconengines,networkinformation,tls "$app/NuanceChan.exe"
        if ($LASTEXITCODE) { throw 'Qtの配置に失敗しました。' }
        # Visual C++ランタイムも並べて置き、開発環境のないPCでも起動できるようにする。
        $runtime = Get-ChildItem "$vs/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
        if (!$runtime) { throw 'Visual C++ランタイムが見つかりません。' }
        Copy-Item "$runtime/*.dll" $app
    }
    if ($Installer) {
        $inno = @($InnoSetup, "$PSScriptRoot/out/inno/ISCC.exe", "${env:ProgramFiles(x86)}/Inno Setup 6/ISCC.exe",
            "$env:LOCALAPPDATA/Programs/Inno Setup 6/ISCC.exe") | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
        if (!$inno) { throw 'Inno Setup 6が見つかりません。https://jrsoftware.org/isdl.php から入手してください。' }
        $version = [regex]::Match((Get-Content CMakeLists.txt -Raw), 'project\(\S+ VERSION ([\d.]+)').Groups[1].Value
        & $inno /Qp "/DVersion=$version" "/DOut=$OutDir" installer/NuanceChan.iss
        if ($LASTEXITCODE) { throw 'インストーラーを作成できませんでした。' }
    }
} finally {
    $env:Path = $previousPath
    Pop-Location
}
