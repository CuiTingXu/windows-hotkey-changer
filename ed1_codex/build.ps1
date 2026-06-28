$ErrorActionPreference = "Stop"

$gxx = Get-Command g++ -ErrorAction SilentlyContinue
if (-not $gxx) {
    throw "g++ was not found in PATH. Install MinGW-w64 or open a shell where g++ is available."
}

New-Item -ItemType Directory -Force -Path ".\bin" | Out-Null

& $gxx.Source -std=c++17 -O2 -static -s `
    ".\main.cpp" `
    -o ".\bin\time_hotkey.exe" `
    -lole32 -lshell32 -luser32 -ladvapi32
if ($LASTEXITCODE -ne 0) {
    throw "g++ failed with exit code $LASTEXITCODE."
}

Copy-Item ".\hotkey.ini" ".\bin\hotkey.ini" -Force

Write-Host "Built .\bin\time_hotkey.exe"
Write-Host "Run it as administrator, or allow the UAC prompt."
