# HPEC build/test/run environment self-check (Windows PowerShell)
# Usage: powershell -ExecutionPolicy Bypass -File scripts\check-env.ps1
$ErrorActionPreference = 'SilentlyContinue'

function Show-Tool($name, $cmd) {
    $src = (Get-Command $cmd).Source
    if ($src) {
        $ver = (& $cmd --version 2>&1 | Select-Object -First 1) -join ''
        [pscustomobject]@{ Tool = $name; State = 'OK'; Version = $ver.Trim(); Path = $src }
    } else {
        [pscustomobject]@{ Tool = $name; State = 'MISSING'; Version = '-'; Path = '-' }
    }
}

Write-Host "==== HPEC environment self-check ====" -ForegroundColor Cyan

$checks = @(
    @{ Name = 'gcc (host)';              Cmd = 'gcc' },
    @{ Name = 'g++ (host)';              Cmd = 'g++' },
    @{ Name = 'clang (host)';            Cmd = 'clang' },
    @{ Name = 'cmake';                   Cmd = 'cmake' },
    @{ Name = 'ninja';                   Cmd = 'ninja' },
    @{ Name = 'ctest';                   Cmd = 'ctest' },
    @{ Name = 'make';                    Cmd = 'make' },
    @{ Name = 'arm-none-eabi-gcc';       Cmd = 'arm-none-eabi-gcc' },
    @{ Name = 'arm-none-eabi-gdb';       Cmd = 'arm-none-eabi-gdb' },
    @{ Name = 'riscv32-unknown-elf-gcc'; Cmd = 'riscv32-unknown-elf-gcc' },
    @{ Name = 'aarch64-linux-gnu-gcc';   Cmd = 'aarch64-linux-gnu-gcc' },
    @{ Name = 'gdb-multiarch';           Cmd = 'gdb-multiarch' },
    @{ Name = 'openocd';                 Cmd = 'openocd' },
    @{ Name = 'qemu-system-arm';         Cmd = 'qemu-system-arm' },
    @{ Name = 'qemu-system-riscv32';     Cmd = 'qemu-system-riscv32' },
    @{ Name = 'qemu-system-aarch64';     Cmd = 'qemu-system-aarch64' },
    @{ Name = 'dtc';                     Cmd = 'dtc' },
    @{ Name = 'mkimage';                 Cmd = 'mkimage' },
    @{ Name = 'vivado';                  Cmd = 'vivado' },
    @{ Name = 'python';                  Cmd = 'python' },
    @{ Name = 'rustc';                   Cmd = 'rustc' },
    @{ Name = 'cargo';                   Cmd = 'cargo' },
    @{ Name = 'clang-format';            Cmd = 'clang-format' },
    @{ Name = 'clang-tidy';              Cmd = 'clang-tidy' },
    @{ Name = 'cppcheck';                Cmd = 'cppcheck' }
)

$missing = 0
$rows = foreach ($c in $checks) {
    $r = Show-Tool $c.Name $c.Cmd
    if ($r.State -eq 'MISSING') { $missing++ }
    $r
}
$rows | Format-Table -AutoSize

# ---- 交叉工具链冒烟测试 ----
Write-Host "---- cross-compiler smoke test ----" -ForegroundColor Cyan
$tmp = Join-Path $env:TEMP 'hpec_probe'
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
Set-Content -Path "$tmp\probe.c" -Value 'int probe(void){return 0;}' -Encoding ascii

$targets = @(
    @{ Compiler = 'arm-none-eabi-gcc';       Args = @('-mcpu=cortex-m3','-mthumb') },
    @{ Compiler = 'riscv32-unknown-elf-gcc'; Args = @('-march=rv32imac_zicsr','-mabi=ilp32') },
    @{ Compiler = 'aarch64-linux-gnu-gcc';   Args = @() }
)
foreach ($t in $targets) {
    if (-not (Get-Command $t.Compiler)) { continue }
    & $t.Compiler @($t.Args) -c "$tmp\probe.c" -o "$tmp\probe.o" 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host ("{0,-26} smoke test OK" -f $t.Compiler) -ForegroundColor Green
    } else {
        Write-Host ("{0,-26} smoke test FAILED" -f $t.Compiler) -ForegroundColor Red
    }
}
Remove-Item -Recurse -Force $tmp

# ---- Rust 交叉目标 ----
Write-Host "---- Rust cross targets ----" -ForegroundColor Cyan
if (Get-Command rustup) {
    $installed = (& rustup target list --installed 2>&1) -join "`n"
    foreach ($t in @('thumbv7em-none-eabihf','thumbv6m-none-eabi','riscv32imac-unknown-none-elf','aarch64-unknown-linux-gnu')) {
        if ($installed -match [regex]::Escape($t)) {
            Write-Host ("{0,-32} installed" -f $t) -ForegroundColor Green
        } else {
            Write-Host ("{0,-32} MISSING  (rustup target add {0})" -f $t) -ForegroundColor Yellow
        }
    }
} else {
    Write-Host "rustup not found" -ForegroundColor Yellow
}

# ---- AI / NPU 环境 ----
Write-Host "---- AI / NPU ----" -ForegroundColor Cyan
if (Get-Command python) {
    $pyver = (& python --version 2>&1) -join ''
    Write-Host ("python: {0}" -f $pyver.Trim())
    & python -c "import rknn" 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host "rknn-toolkit2: installed" -ForegroundColor Green
    } else {
        Write-Host "rknn-toolkit2: MISSING (needs Python 3.10/3.12 venv)" -ForegroundColor Yellow
    }
}

Write-Host ""
if ($missing -eq 0) {
    Write-Host "All base tools ready." -ForegroundColor Green
} else {
    Write-Host "$missing base tool(s) missing (aarch64/dtc/mkimage need Ubuntu VM; cppcheck optional)." -ForegroundColor Yellow
}
