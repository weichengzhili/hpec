param(
    [switch]$Strict
)

$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
Set-Location $root

$buildDir = Join-Path $root 'build'
New-Item -ItemType Directory -Force $buildDir | Out-Null

$flags = @(
    '-std=c11',
    '-Wall', '-Wextra', '-Wpedantic',
    '-Wshadow', '-Wundef',
    '-Wcast-qual', '-Wcast-align',
    '-Wpointer-arith', '-Wwrite-strings',
    '-Wstrict-prototypes', '-Wmissing-prototypes',
    '-Wold-style-definition', '-Wvla',
    '-Werror'
)

# -Strict matches the HPEC_STRICT_WARNINGS set used by the host-release preset.
if ($Strict) {
    $flags += @(
        '-Wconversion', '-Wsign-conversion', '-Wdouble-promotion',
        '-Wformat=2', '-Wnull-dereference'
    )
}

$includes = @(
    '-I', (Join-Path $root 'kernel/lock/include'),
    '-I', (Join-Path $root 'kernel/irq/include'),
    '-I', (Join-Path $root 'kernel/workqueue/include'),
    '-I', (Join-Path $root 'kernel/mm/include'),
    '-I', (Join-Path $root 'kernel/dma/include'),
    '-I', (Join-Path $root 'kernel/device-model/include'),
    '-I', (Join-Path $root 'kernel/platform-driver/include'),
    '-I', (Join-Path $root 'kernel/char-device/include'),
    '-I', (Join-Path $root 'kernel/block-device/include'),
    '-I', (Join-Path $root 'kernel/net-device/include'),
    '-I', (Join-Path $root 'kernel/scheduler/include'),
    '-I', (Join-Path $root 'kernel/realtime/include'),
    '-I', (Join-Path $root 'kernel/debug/include'),
    '-I', (Join-Path $root 'kernel/security/include'),
    '-I', (Join-Path $root 'kernel/kernel-arch/include'),
    '-I', (Join-Path $root 'foundation/status/include'),
    '-I', (Join-Path $root 'foundation/test-verify/include')
)

$sources = @(
    (Join-Path $root 'kernel/lock/include/src/lock.c'),
    (Join-Path $root 'kernel/irq/include/src/irq.c'),
    (Join-Path $root 'kernel/workqueue/include/src/workqueue.c'),
    (Join-Path $root 'kernel/mm/include/src/mm.c'),
    (Join-Path $root 'kernel/dma/include/src/dma.c'),
    (Join-Path $root 'kernel/device-model/include/src/device_model.c'),
    (Join-Path $root 'kernel/platform-driver/include/src/platform.c'),
    (Join-Path $root 'kernel/char-device/include/src/cdev.c'),
    (Join-Path $root 'kernel/block-device/include/src/block.c'),
    (Join-Path $root 'kernel/net-device/include/src/netdev.c'),
    (Join-Path $root 'kernel/scheduler/include/src/sched.c'),
    (Join-Path $root 'kernel/realtime/include/src/realtime.c'),
    (Join-Path $root 'kernel/debug/include/src/debug.c'),
    (Join-Path $root 'kernel/security/include/src/security.c'),
    (Join-Path $root 'kernel/kernel-arch/include/src/kernel_arch.c'),
    (Join-Path $root 'kernel/tests/test_l1_kernel_integration.c')
)

$exe = Join-Path $buildDir 'kernel_integration.exe'

& gcc @flags @includes @sources -o $exe
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

& $exe
exit $LASTEXITCODE
