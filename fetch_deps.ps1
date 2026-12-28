# Download what MGRRFix builds against and ships with into external\ (SDL is a git submodule).
#   .\fetch_deps.ps1
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue" # Invoke-WebRequest is very slow with the progress bar
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$external = Join-Path $PSScriptRoot "external"
$temp = Join-Path ([IO.Path]::GetTempPath()) "mgrrfix-deps"
New-Item -ItemType Directory -Force $external, $temp | Out-Null

function Get-Verified([string]$Url, [string]$Sha256) {
    $out = Join-Path $temp (Split-Path $Url -Leaf)
    Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $out
    if ((Get-FileHash $out -Algorithm SHA256).Hash -ne $Sha256) { throw "$Url does not match its checksum" }
    return $out
}

# libmem 5.1.5, 32-bit static library for /MD builds
$libmem = Join-Path $external "libmem-i686"
if (-not (Test-Path (Join-Path $libmem "lib\release\libmem.lib"))) {
    Write-Host "libmem"
    $name = "libmem-5.1.5-i686-windows-msvc-static-md"
    $tgz = Get-Verified "https://github.com/rdbo/libmem/releases/download/5.1.5/$name.tar.gz" `
        "9bcc910932f5094a0d955f4d7a563352b669daaa4300a53def03b7b79259f616"
    & "$env:SystemRoot\System32\tar.exe" -xzf $tgz -C $temp
    if ($LASTEXITCODE -ne 0) { throw "could not extract $tgz" }
    if (Test-Path $libmem) { Remove-Item $libmem -Recurse -Force }
    Move-Item (Join-Path $temp $name) $libmem
}

# Ultimate ASI Loader 9.7.4, 32-bit
$loader = Join-Path $external "asi-loader"
if (-not (Test-Path (Join-Path $loader "dinput8.dll"))) {
    Write-Host "Ultimate ASI Loader"
    $zip = Get-Verified "https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v9.7.4/Ultimate-ASI-Loader-NoPDB.zip" `
        "14b3a1ad018899571ac9aa01482977f3c6d49e6cba99f552d01c5acacd1315e1"
    Expand-Archive $zip $loader -Force
    Invoke-WebRequest -UseBasicParsing "https://raw.githubusercontent.com/ThirteenAG/Ultimate-ASI-Loader/v9.7.4/license" `
        -OutFile (Join-Path $loader "license.txt")
}

Remove-Item $temp -Recurse -Force
Write-Host "done" -ForegroundColor Green
