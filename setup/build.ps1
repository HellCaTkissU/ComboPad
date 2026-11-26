# Собрать установщик dist\ComboPad-Setup-<версия>.exe (Windows): внутри ComboPad.exe.
# Запуск из корня репозитория:  powershell -File setup\build.ps1
# Нужно: Visual Studio 2022 Build Tools (C++), CMake (есть в Build Tools), Go.
param(
  # Папка сборки C++. По умолчанию — во временной папке: у MSBuild предел длины пути 260 символов.
  [string]$BuildDir = (Join-Path $env:TEMP 'combopad-build')
)
$ErrorActionPreference = 'Stop'
$BuildDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDir)
$root = Split-Path -Parent $PSScriptRoot
$verLine = Select-String -Path (Join-Path $root 'windows\src\version.h') -Pattern 'COMBOPAD_VERSION "([0-9.]+)"'
$ver = $verLine.Matches[0].Groups[1].Value
Write-Host "ComboPad $ver"

# 1. Программа: ComboPad.exe (окно, значок, загрузчик WebView2 — внутри exe).
cmake -S (Join-Path $root 'windows') -B $BuildDir -A x64 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'cmake: настройка не удалась' }
cmake --build $BuildDir --config Release --clean-first
if ($LASTEXITCODE -ne 0) { throw 'cmake: сборка ComboPad.exe не удалась' }
$exe = Join-Path $BuildDir 'Release\ComboPad.exe'

# 2. Содержимое установщика: payload.zip.
$stage = Join-Path $BuildDir 'payload'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item $exe $stage
Copy-Item (Join-Path $root 'windows\THIRD-PARTY-NOTICES.txt') $stage
$payload = Join-Path $PSScriptRoot 'payload.zip'
Remove-Item $payload -ErrorAction SilentlyContinue
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $payload

# 3. Установщик (Go): значок, манифест и сведения о версии — в exe.
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$out = Join-Path $dist "ComboPad-Setup-$ver.exe"
Push-Location $PSScriptRoot
try {
  go run github.com/tc-hib/go-winres@v0.3.3 simply --arch amd64 --out rsrc --manifest gui --icon combopad.ico --product-name ComboPad --file-description "ComboPad Setup" --copyright "(c) 2026 ComboPad" --product-version $ver --file-version $ver --original-filename "ComboPad-Setup-$ver.exe"
  if ($LASTEXITCODE -ne 0) { throw 'go-winres: не удалось' }
  go build -trimpath -ldflags "-s -w -H windowsgui -X main.Version=$ver" -o $out .
  if ($LASTEXITCODE -ne 0) { throw 'go build: установщик не собрался' }
} finally {
  Pop-Location
}

# 4. Контрольная сумма (её проверяет обновление из программы) и программа без установщика.
$hash = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText("$out.sha256", "$hash  ComboPad-Setup-$ver.exe`n")
Copy-Item $exe (Join-Path $dist 'ComboPad.exe') -Force
Get-Item $out, (Join-Path $dist 'ComboPad.exe') | Select-Object Name, Length
