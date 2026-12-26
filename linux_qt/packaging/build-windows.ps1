# Builds Gantlett's Windows installer: the app, its MCP server, and the Qt they need.
#
#   powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1
#
# It needs Git, Inno Setup 6, and Qt's MinGW kit with the MinGW, CMake, and Ninja that Qt's
# installer offers. Everything lands in linux_qt\build-windows. The tests run on the way, and
# what's to be installed is checked with Qt nowhere on PATH.
#
#   -QtRoot    where Qt is installed (C:\Qt)
#   -QtVersion which Qt to use (the newest there)
param(
    [string]$QtRoot = 'C:\Qt',
    [string]$QtVersion = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$QtKeychainCommit = 'e63da2868465db18eb35a312b2635c26fdc46923'   # v0.14.0, as the AppImage has

$Port = Split-Path -Parent $PSScriptRoot
$Root = Split-Path -Parent $Port
$Work = Join-Path $Port 'build-windows'
$Stage = Join-Path $Work 'Gantlett'

function Say($text) { Write-Host "`n== $text" }

# Runs a program, and stops if it fails, which PowerShell wouldn't.
function Run([string]$program, [string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$program failed ($LASTEXITCODE)" }
}

# CMake takes a backslash for an escape.
function Slashes([string]$path) { $path.Replace('\', '/') }

# The newest folder of these that exists, by the number in its name.
function Newest([string]$pattern) {
    Get-Item $pattern -ErrorAction SilentlyContinue |
        Sort-Object { [version](($_.FullName -replace '^.*?(\d+\.\d+\.\d+).*$', '$1') -replace '^\D.*$', '0.0.0') } |
        Select-Object -Last 1
}

$found = Select-String -Path (Join-Path $Port 'CMakeLists.txt') -Pattern '^project\(Gantlett VERSION ([0-9.]+)'
if (-not $found) { throw "CMakeLists.txt doesn't say which version this is" }
$Version = $found.Matches[0].Groups[1].Value

if ($QtVersion) { $kit = Get-Item (Join-Path $QtRoot "$QtVersion\mingw_64") }
else { $kit = Newest (Join-Path $QtRoot '6.*\mingw_64') }
if (-not $kit) { throw "There's no Qt 6 MinGW kit in $QtRoot. Say where Qt is with -QtRoot." }
$Qt = $kit.FullName
$QtVersion = $kit.Parent.Name

$mingw = Get-Item (Join-Path $QtRoot 'Tools\mingw*_64') -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
if (-not $mingw) { throw "There's no MinGW in $QtRoot\Tools. Add it with Qt's Maintenance Tool." }

$inno = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
          "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $inno) { throw "Inno Setup 6 isn't installed. Get it from https://jrsoftware.org, or with: winget install JRSoftware.InnoSetup" }

$savedPath = $env:PATH
$savedPlatform = $env:QT_QPA_PLATFORM
try {
    $env:PATH = "$($mingw.FullName)\bin;$Qt\bin;$QtRoot\Tools\Ninja;$QtRoot\Tools\CMake_64\bin;$savedPath"
    foreach ($tool in 'git', 'cmake', 'ctest', 'ninja', 'g++') {
        if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { throw "$tool isn't installed" }
    }
    New-Item -ItemType Directory -Force $Work | Out-Null

    Say "QtKeychain, with Qt $QtVersion"
    $keychain = Join-Path $Work "qtkeychain-$QtVersion"
    $keychainSource = Join-Path $Work 'qtkeychain-source'
    if (-not (Test-Path "$keychainSource\.git")) {
        Run git @('clone', '-q', 'https://github.com/frankosterfeld/qtkeychain.git', $keychainSource)
    }
    # By commit, which is its own checksum.
    Run git @('-C', $keychainSource, 'checkout', '-q', $QtKeychainCommit)
    Run cmake @('-S', (Slashes $keychainSource), '-B', (Slashes "$keychain-build"), '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_CXX_COMPILER=g++', '-DBUILD_WITH_QT6=ON', '-DBUILD_TRANSLATIONS=OFF', '-DBUILD_TEST_APPLICATION=OFF',
        "-DCMAKE_PREFIX_PATH=$(Slashes $Qt)", "-DCMAKE_INSTALL_PREFIX=$(Slashes $keychain)")
    Run cmake @('--build', "$keychain-build")
    Run cmake @('--install', "$keychain-build")

    Say "Building Gantlett $Version"
    $build = Join-Path $Work "build-$QtVersion"
    Run cmake @('-S', (Slashes $Port), '-B', (Slashes $build), '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=g++',
        "-DCMAKE_PREFIX_PATH=$(Slashes $Qt);$(Slashes $keychain)")
    if (-not (Select-String -Quiet -Path "$build\CMakeCache.txt" -Pattern '^Qt6Keychain_DIR:PATH=.*/')) { throw 'It would be built without QtKeychain' }
    Run cmake @('--build', $build)

    Say 'Testing'
    $env:PATH = "$keychain\bin;$env:PATH"
    # With no console window, as on GitHub, they'd tell only a debugger why they failed.
    $env:QT_ASSUME_STDERR_HAS_CONSOLE = '1'
    Run ctest @('--test-dir', $build, '--output-on-failure', '-j', '4')
    # Credential Manager for real, with an entry it removes.
    $env:GANTLETT_LIVE_KEYRING = '1'
    Run "$build\tst_gitlab.exe" @('liveKeyring')

    Say 'Assembling'
    if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
    Run cmake @('--install', $build, '--prefix', $Stage)
    # What everything in it asks us to pass on.
    $docs = Join-Path $Stage 'share\doc\gantlett'
    Copy-Item "$PSScriptRoot\THIRD-PARTY-windows.md" "$docs\THIRD-PARTY.md"
    Copy-Item "$PSScriptRoot\licenses\*.txt" $docs
    Copy-Item "$keychainSource\COPYING" "$docs\qtkeychain-COPYING.txt"
    Set-Content -Encoding ASCII "$docs\qt-version.txt" $QtVersion

    Say "Checking what's to be installed"
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    foreach ($file in 'bin\gantlett.exe', 'bin\gantlett-mcp.exe', 'bin\Qt6Core.dll', 'bin\libstdc++-6.dll') {
        if (-not (Test-Path (Join-Path $Stage $file))) { throw "$file is missing" }
    }
    if (-not (Get-ChildItem "$Stage\bin\*qt6keychain*.dll")) { throw "QtKeychain's DLL is missing" }
    if (-not (Get-ChildItem $Stage -Recurse -Filter 'qschannelbackend.dll')) { throw "Qt's TLS plugin is missing, so nothing could be fetched over HTTPS" }
    $about = (Get-Item "$Stage\bin\gantlett.exe").VersionInfo.ProductVersion
    if ($about -ne $Version) { throw "gantlett.exe says it's version '$about', not $Version" }
    $answer = '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"check","version":"1"}}}' |
        & "$Stage\bin\gantlett-mcp.exe"
    if ("$answer" -notlike '*"serverInfo"*') { throw "The MCP server doesn't answer" }
    # It opens a chart and stays up until it's stopped.
    $sample = Join-Path $Root 'samples\Autonomous Vehicle Retrofit.gantt'
    $app = Start-Process -PassThru "$Stage\bin\gantlett.exe" "`"$sample`""
    Start-Sleep -Seconds 8
    if ($app.HasExited) { throw "Gantlett doesn't stay open (it ended with $($app.ExitCode))" }
    Stop-Process -Id $app.Id

    Say 'Packing'
    Run $inno @('/Qp', "/DAppVersion=$Version", "/DStage=$Stage", "/DOutputDir=$Work", "$PSScriptRoot\gantlett.iss")
    $setup = Join-Path $Work "Gantlett-$Version-windows-x64.exe"
    $sum = (Get-FileHash -Algorithm SHA256 $setup).Hash.ToLower()
    # As sha256sum writes it, with its line ending.
    [IO.File]::WriteAllText("$setup.sha256", "$sum  $(Split-Path -Leaf $setup)`n")
    Say "Built $setup"
    Write-Host $sum
}
finally {
    $env:PATH = $savedPath
    $env:QT_QPA_PLATFORM = $savedPlatform
    Remove-Item Env:\GANTLETT_LIVE_KEYRING, Env:\QT_ASSUME_STDERR_HAS_CONSOLE -ErrorAction SilentlyContinue
}
