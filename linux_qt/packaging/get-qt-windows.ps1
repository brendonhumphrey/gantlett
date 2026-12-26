# Fetches the Qt that build-windows.ps1 needs, for a machine without Qt's installer, such as
# GitHub's: the parts of the MinGW kit Gantlett uses, and MinGW itself.
#
#   powershell -ExecutionPolicy Bypass -File packaging\get-qt-windows.ps1 -QtRoot C:\Qt
#   powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1 -QtRoot C:\Qt
#
# They're Qt's own archives, as its installer fetches, each pinned by its checksum. It needs
# 7-Zip. CMake and Ninja come from the machine.
param(
    [Parameter(Mandatory = $true)][string]$QtRoot
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$QtVersion = '6.11.2'
$Desktop = 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop'
$Kit = "$Desktop/qt6_6112/qt6_6112_mingw/qt.qt6.6112.win64_mingw/6.11.2-0-202608131017"
$Built = 'Windows-Windows_11_24H2-Mingw-Windows-Windows_11_24H2-X86_64.7z'

$KitFolder = Join-Path $QtRoot "$QtVersion\mingw_64"
$Archives = @(
    @{ Url = "${Kit}qtbase-$Built"; Into = $KitFolder
       Sum = '8bbd42aa6b7dbb3ac9c88762bbf6f974e29348054186ef5cb920b105c786d81d' }
    @{ Url = "${Kit}qtsvg-$Built"; Into = $KitFolder
       Sum = 'ef549555ca64d160a32ea2f794ceb7d05d323a70896e7c55410c0aed24b7ba05' }
    # The compiler's runtime, which sits beside Qt's own DLLs.
    @{ Url = "${Kit}MinGW-w64-x86_64-13.1.0-release-posix-seh-msvcrt-rt_v11-rev1-runtime.7z"; Into = "$KitFolder\bin"
       Sum = '59bc6ce1e1365373617898c745f42ebf87f0714c5d02311a35726936f369e1b4' }
    # Its files are already in Tools\mingw1310_64.
    @{ Url = "$Desktop/tools_mingw1310/qt.tools.win64_mingw1310/13.1.0-202407240918mingw1310.7z"; Into = $QtRoot
       Sum = 'a7b502294a903b64fccd4a41ba39f48d3f6c9a5ece167f0cfaeac920d15b344f' }
)

$sevenZip = @('7z', "$env:ProgramFiles\7-Zip\7z.exe") | Where-Object { Get-Command $_ -ErrorAction SilentlyContinue } | Select-Object -First 1
if (-not $sevenZip) { throw "7-Zip isn't installed" }

$download = Join-Path $QtRoot 'download.7z'
New-Item -ItemType Directory -Force $QtRoot | Out-Null
foreach ($archive in $Archives) {
    Write-Host "== $(Split-Path -Leaf $archive.Url)"
    # curl.exe is Windows' own; plain curl is PowerShell's name for something else.
    & curl.exe --fail --silent --show-error --location --retry 5 --retry-delay 5 --output $download $archive.Url
    if ($LASTEXITCODE -ne 0) { throw "It couldn't be downloaded ($LASTEXITCODE)" }
    $sum = (Get-FileHash -Algorithm SHA256 $download).Hash.ToLower()
    if ($sum -ne $archive.Sum) { throw "Its checksum is $sum, not $($archive.Sum)" }
    & $sevenZip x -y -bso0 -bsp0 "-o$($archive.Into)" $download
    if ($LASTEXITCODE -ne 0) { throw "It couldn't be unpacked ($LASTEXITCODE)" }
    Remove-Item $download
}
foreach ($file in "$KitFolder\bin\windeployqt.exe", "$KitFolder\bin\Qt6Svg.dll", "$KitFolder\bin\libstdc++-6.dll", "$QtRoot\Tools\mingw1310_64\bin\g++.exe") {
    if (-not (Test-Path $file)) { throw "$file isn't where it should be" }
}
Write-Host "Qt $QtVersion is in $QtRoot"
