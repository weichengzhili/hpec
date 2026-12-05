# L2 compile-artifact check: bit ops should inline, no hidden calls
# Usage: powershell -ExecutionPolicy Bypass -File scripts\l2-check.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $obj = Join-Path $env:TEMP 'hpec_bit_register_l2.o'
    gcc -O2 -std=c11 -I driver/bit-register/include -c `
        driver/bit-register/include/src/bit_register.c -o $obj
    if ($LASTEXITCODE -ne 0) { throw "compile failed" }

    $calls = (objdump -d $obj | Select-String -Pattern '\bcall\b' | Measure-Object).Count
    Write-Host ("call instructions: {0}" -f $calls)

    $lines = objdump -d $obj
    $func = ''
    $memCount = @{}
    foreach ($line in $lines) {
        if ($line -match '^[0-9a-f]+ <(.+)>:') {
            $func = $Matches[1]
            if (-not $memCount.ContainsKey($func)) { $memCount[$func] = 0 }
        }
        elseif ($func -and $line -match '\b(mov|movl|movb|movw|movq|ldr|str)\b') {
            $memCount[$func]++
        }
    }
    $memCount.GetEnumerator() | Sort-Object Name | ForEach-Object {
        Write-Host ("  {0,-22} memory ops {1}" -f $_.Key, $_.Value)
    }

    if ($calls -gt 0) {
        Write-Host "L2 FAIL: function call found, bit ops not fully inlined." -ForegroundColor Red
        exit 1
    }
    Write-Host "L2 PASS: no function call." -ForegroundColor Green
}
finally {
    Pop-Location
}
