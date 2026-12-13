#!/usr/bin/env bash
# HPEC 编译/测试/运行环境自检脚本（Linux / Ubuntu）
set -u

echo "==== HPEC environment self-check ===="

check() {
    local name="$1" cmd="$2"
    if command -v "$cmd" >/dev/null 2>&1; then
        local ver
        ver="$("$cmd" --version 2>&1 | head -n1)"
        printf '%-30s OK      %s\n' "$name" "$ver"
    else
        printf '%-30s MISSING\n' "$name"
    fi
}

check 'gcc (host)'              gcc
check 'g++ (host)'              g++
check 'clang (host)'            clang
check 'cmake'                   cmake
check 'ninja'                   ninja
check 'ctest'                   ctest
check 'make'                    make
check 'arm-none-eabi-gcc'       arm-none-eabi-gcc
check 'arm-none-eabi-gdb'       arm-none-eabi-gdb
check 'riscv32-unknown-elf-gcc' riscv32-unknown-elf-gcc
check 'aarch64-linux-gnu-gcc'   aarch64-linux-gnu-gcc
check 'gdb-multiarch'           gdb-multiarch
check 'openocd'                 openocd
check 'qemu-system-arm'         qemu-system-arm
check 'qemu-system-riscv32'     qemu-system-riscv32
check 'qemu-system-aarch64'     qemu-system-aarch64
check 'qemu-aarch64-static'     qemu-aarch64-static
check 'dtc'                     dtc
check 'mkimage'                 mkimage
check 'python3'                 python3
check 'rustc'                   rustc
check 'cargo'                   cargo
check 'clang-format'            clang-format
check 'clang-tidy'              clang-tidy
check 'cppcheck'                cppcheck

echo "---- cross-compiler smoke test ----"
tmp="$(mktemp -d)"
echo 'int probe(void){return 0;}' > "$tmp/probe.c"

for pair in \
    "arm-none-eabi-gcc|-mcpu=cortex-m3 -mthumb" \
    "riscv32-unknown-elf-gcc|-march=rv32imac_zicsr -mabi=ilp32" \
    "aarch64-linux-gnu-gcc|"
do
    compiler="${pair%%|*}"
    flags="${pair#*|}"
    if ! command -v "$compiler" >/dev/null 2>&1; then
        continue
    fi
    if $compiler $flags -c "$tmp/probe.c" -o "$tmp/probe.o" 2>/dev/null; then
        printf '%-26s smoke test OK\n' "$compiler"
    else
        printf '%-26s smoke test FAILED\n' "$compiler"
    fi
done
rm -rf "$tmp"

echo "---- Rust cross targets ----"
if command -v rustup >/dev/null 2>&1; then
    installed="$(rustup target list --installed 2>/dev/null)"
    for t in thumbv7em-none-eabihf thumbv6m-none-eabi riscv32imac-unknown-none-elf aarch64-unknown-linux-gnu; do
        if echo "$installed" | grep -qx "$t"; then
            printf '%-32s installed\n' "$t"
        else
            printf '%-32s MISSING  (rustup target add %s)\n' "$t" "$t"
        fi
    done
else
    echo "rustup not found"
fi

echo "---- AI / NPU ----"
if command -v python3 >/dev/null 2>&1; then
    python3 --version
    if python3 -c "import rknn" 2>/dev/null; then
        echo "rknn-toolkit2: installed"
    else
        echo "rknn-toolkit2: MISSING (needs Python 3.10/3.12 venv)"
    fi
fi
