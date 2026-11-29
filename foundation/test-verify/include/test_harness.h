/*
 * test-verify —— 轻量测试框架
 * 对应文档: ../测试与验证策略.md
 * 职责: 零依赖的断言/用例/统计原语，主机与 QEMU 固件通用。
 */
#ifndef TEST_HARNESS_H
#define TEST_HARNESS_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*test_fn_t)(void);

static int th_pass = 0;
static int th_fail = 0;

#define TEST_ASSERT(cond, msg)                                                \
    do {                                                                      \
        if (!(cond)) {                                                        \
            printf("[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));          \
            th_fail++;                                                        \
            return;                                                           \
        }                                                                     \
    } while (0)

#define TEST_ASSERT_EQ(got, expect, name)                                     \
    do {                                                                      \
        long _g = (long)(got);                                                \
        long _e = (long)(expect);                                             \
        if (_g != _e) {                                                       \
            printf("[FAIL] %s: got=0x%lx expect=0x%lx (%s:%d)\n",             \
                   (name), _g, _e, __FILE__, __LINE__);                       \
            th_fail++;                                                        \
            return;                                                           \
        }                                                                     \
    } while (0)

#define TEST_RUN(name, fn)                                                    \
    do {                                                                      \
        printf("[RUN ] %s\n", (name));                                        \
        int _before = th_fail;                                                \
        (fn)();                                                               \
        if (th_fail == _before) {                                             \
            th_pass++;                                                        \
            printf("[ OK ] %s\n", (name));                                    \
        }                                                                     \
    } while (0)

#define TEST_SUMMARY()                                                        \
    do {                                                                      \
        printf("\n[SUMMARY] pass=%d fail=%d\n", th_pass, th_fail);            \
    } while (0)

#define MMIO_FAKE_BASE(n) static volatile unsigned int th_fake_mmio[(n)]
#define MMIO_READ(addr)   (*(volatile unsigned int *)(addr))
#define MMIO_WRITE(addr, v) (*(volatile unsigned int *)(addr) = (v))

#ifdef __cplusplus
}
#endif

#endif /* TEST_HARNESS_H */
