# HPEC layered test runner (L0 -> L3)
# Usage: powershell -ExecutionPolicy Bypass -File scripts\run-tests.ps1 [-WithQemu]
param(
    [switch]$WithQemu
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    Write-Host "==== L0/L1 host unit tests ====" -ForegroundColor Cyan
    cmake --preset host-debug | Out-Null
    cmake --build --preset host-debug | Out-Null
    ctest --preset host-debug
    if ($LASTEXITCODE -ne 0) { throw "host tests failed (L0/L1)" }

    if ($WithQemu) {
        Write-Host "==== L3 firmware tests ====" -ForegroundColor Cyan
        cmake --preset arm-mcu | Out-Null
        cmake --build --preset arm-mcu | Out-Null
        # L3 已由项目级构建自动注册为 CTest 用例，这里不再指定具体固件路径
        ctest --test-dir (Join-Path $root 'build/arm-mcu') --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw "firmware tests failed (L3)" }
    }

    Write-Host "ALL PASSED" -ForegroundColor Green
}
finally {
    Pop-Location
}
