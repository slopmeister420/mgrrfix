# Build MGRRFix, check it offline against the game exe, and package it.
#   .\build.ps1              build, check, package into dist\MGRRFix
#   .\build.ps1 -Deploy      also copy the package into the game folder
#   .\build.ps1 -Uninstall   remove it from the game folder (MGRRFix.ini is kept)
param(
    [switch]$Deploy,
    [switch]$Uninstall,
    [string]$Config = "Release",
    [string]$GameDir = "D:\SteamLibrary\steamapps\common\METAL GEAR RISING REVENGEANCE"
)

$root = $PSScriptRoot
$package = Join-Path $root "dist\MGRRFix"
$files = "MGRRFix.asi", "dinput8.dll"
# earlier versions shipped loader settings; the loader's defaults work, so it is removed from the game
$stale = "dinput8.ini"

if ($Uninstall) {
    foreach ($f in $files + $stale + "MGRRFix.log") { Remove-Item (Join-Path $GameDir $f) -ErrorAction SilentlyContinue }
    Write-Host "Removed MGRRFix from $GameDir (MGRRFix.ini kept)" -ForegroundColor Green
    return
}

& (Join-Path $root "fetch_deps.ps1")

$build = Join-Path $root "build"
cmake -S $root -B $build -A Win32
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }
cmake --build $build --config $Config --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed." }

$bin = Join-Path $build $Config
$exe = Join-Path $GameDir "METAL GEAR RISING REVENGEANCE.exe"
if (Test-Path $exe) {
    & (Join-Path $bin "sigcheck.exe") $exe
    if ($LASTEXITCODE -ne 0) { throw "Code sites do not match the game exe." }
} elseif ($Deploy) {
    throw "No game in $GameDir (pass -GameDir)."
} else {
    Write-Warning "No game in $GameDir, code sites not checked."
}

# the menu label builder, against every language's option text when it has been extracted
$mcds = Get-ChildItem (Join-Path $root "research\ui") -Recurse -Filter messoption.mcd -ErrorAction SilentlyContinue
if ($mcds) {
    & (Join-Path $bin "mcdtest.exe") ($mcds | ForEach-Object FullName)
    if ($LASTEXITCODE -ne 0) { throw "Label builder failed." }
    python (Join-Path $root "tools\mcd_check.py") ($mcds | ForEach-Object FullName)
    if ($LASTEXITCODE -ne 0) { throw "Label check failed." }
}

New-Item -ItemType Directory -Force $package | Out-Null
Copy-Item (Join-Path $bin "MGRRFix.asi") $package -Force
# Ultimate ASI Loader (x86, MIT); the game imports dinput8, so it loads as that
Copy-Item (Join-Path $root "external\asi-loader\dinput8.dll") $package -Force
Remove-Item (Join-Path $package $stale) -ErrorAction SilentlyContinue
Copy-Item (Join-Path $root "README.md"), (Join-Path $root "LICENSE") $package -Force
# licenses of what is linked in or shipped alongside
$licenses = Join-Path $package "licenses"
New-Item -ItemType Directory -Force $licenses | Out-Null
Copy-Item (Join-Path $root "external\libmem-i686\licenses\*") $licenses -Force
Copy-Item (Join-Path $root "external\SDL\LICENSE.txt") (Join-Path $licenses "sdl-license.txt") -Force
Copy-Item (Join-Path $root "external\asi-loader\license.txt") (Join-Path $licenses "ultimate-asi-loader-license.txt") -Force
Write-Host "Packaged $package" -ForegroundColor Green

if ($Deploy) {
    foreach ($f in $files) { Copy-Item (Join-Path $package $f) $GameDir -Force }
    Remove-Item (Join-Path $GameDir $stale) -ErrorAction SilentlyContinue
    Write-Host "Deployed to $GameDir" -ForegroundColor Green
}
