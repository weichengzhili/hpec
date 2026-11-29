/* L3 QEMU 固件：在 Cortex-M3 上运行位寄存器逻辑
 * 通用启动/链接/输出设施来自 verify/platforms/arm-cortex-m3/。
 * 运行：qemu-system-arm -M lm3s6965evb -kernel <elf> -semihosting -nographic -monitor none
 */
#include <stdint.h>
#include "../../../verify/platforms/arm-cortex-m3/semihosting.h"
#include "../include/bit_register.h"

static int failures;

static void check(int cond, const char *msg)
{
    if (cond == 0) {
        hpec_sh_puts("[FAIL] ");
        hpec_sh_puts(msg);
        hpec_sh_puts("\n");
        failures++;
    }
}

int main(void)
{
    reg_field_desc f = {
        .offset      = 0u,
        .field_off   = 4u,
        .field_width = 8u,
        .access      = REG_ACCESS_RW,
        .reset_val   = 0u,
        .name        = "TEST_FIELD",
        .desc        = "qemu field"
    };

    hpec_sh_puts("[QEMU] bit-register on Cortex-M3\n");

    check(reg_field_get(0x00000AB0u, &f) == 0xABu, "extract 0xAB");
    check(reg_field_set(0xFFFFFFFFu, &f, 0x12u) == 0xFFFFF12Fu, "set 0x12");
    check(reg_field_set(0u, &f, 0xFFu) == 0x00000FF0u, "set 0xFF");
    check(reg_field_set(0xFFFFFFFFu, &f, 0x100u) == 0xFFFFF00Fu, "truncate 0x100");

    if (failures == 0) {
        hpec_sh_puts("[QEMU] PASS\n");
        hpec_sh_exit(0);
    }
    hpec_sh_puts("[QEMU] FAIL\n");
    hpec_sh_exit(1);
    return 0;
}
