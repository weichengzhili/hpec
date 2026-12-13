/*
 * debug-log —— 调试与工具链接口
 * 对应文档: ../01-c/c-09-调试与工具链.md
 * 职责: 日志分级接口、断言、崩溃转储、环形缓冲追踪。
 */
#ifndef DEBUG_LOG_H
#define DEBUG_LOG_H

#include <stdint.h>
#include <stddef.h>

/* HPEC_ 规范名；LOG_* 旧名保留兼容别名，避免与 <syslog.h> 冲突。 */
typedef enum {
    HPEC_LOG_FATAL = 0,
    HPEC_LOG_ERROR,
    HPEC_LOG_WARN,
    HPEC_LOG_INFO,
    HPEC_LOG_DEBUG,
    HPEC_LOG_TRACE,
    HPEC_LOG_LEVEL_COUNT
} log_level_t;

#define LOG_FATAL       HPEC_LOG_FATAL
#define LOG_ERROR       HPEC_LOG_ERROR
#define LOG_WARN        HPEC_LOG_WARN
#define LOG_INFO        HPEC_LOG_INFO
#define LOG_DEBUG       HPEC_LOG_DEBUG
#define LOG_TRACE       HPEC_LOG_TRACE
#define LOG_LEVEL_COUNT HPEC_LOG_LEVEL_COUNT

void log_set_level(log_level_t level);
log_level_t log_get_level(void);
void log_write(log_level_t level, const char *tag, const char *fmt, ...);

void debug_assert_fail(const char *file, int line, const char *condition);
#define HPEC_DEBUG_ASSERT(condition) \
    ((void)((condition) ? 0 : debug_assert_fail(__FILE__, __LINE__, #condition)))
#define DEBUG_ASSERT(condition) HPEC_DEBUG_ASSERT(condition)

typedef struct {
    uint32_t pc;
    uint32_t lr;
    uint32_t sp;
    uint32_t regs[16];
} crash_frame_t;

void debug_crash_dump(const crash_frame_t *frame);
void debug_crash_store_to_nvm(const crash_frame_t *frame);

void trace_event(uint32_t event_id, uint32_t payload_0, uint32_t payload_1);
void trace_dump(void);

#endif /* DEBUG_LOG_H */
