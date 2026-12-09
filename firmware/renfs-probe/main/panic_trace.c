#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_private/panic_internal.h"
#include "xtensa_context.h"

typedef struct {
    uint32_t magic;
    uint32_t pc;
    uint32_t return_pc;
    uint32_t cause;
    uint32_t address;
    uint32_t exception;
} RenfsPanic;

#define RENFS_PANIC_MAGIC 0x524e4653u
static RTC_NOINIT_ATTR volatile RenfsPanic saved_panic;

void __real_esp_panic_handler(panic_info_t *info);

void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info) {
    saved_panic.magic = 0;
    saved_panic.pc = (uintptr_t)info->addr;
    saved_panic.exception = info->exception;
    const XtExcFrame *frame = info->frame;
    saved_panic.return_pc = frame ? frame->a0 : 0;
    saved_panic.cause = frame ? frame->exccause : 0;
    saved_panic.address = frame ? frame->excvaddr : 0;
    saved_panic.magic = RENFS_PANIC_MAGIC;
    __real_esp_panic_handler(info);
}

bool renfsReadPanic(uint32_t *values) {
    if (saved_panic.magic != RENFS_PANIC_MAGIC) return false;
    values[0] = saved_panic.pc;
    values[1] = saved_panic.return_pc;
    values[2] = saved_panic.cause;
    values[3] = saved_panic.address;
    values[4] = saved_panic.exception;
    saved_panic.magic = 0;
    return true;
}

static RTC_NOINIT_ATTR char last_checkpoint[64];

void renfsCheckpoint(const char *phase, const char *path) {
    snprintf(last_checkpoint, sizeof(last_checkpoint), "%s %.44s", phase, path);
    if (!heap_caps_check_integrity_all(true)) abort();
}

const char *renfsLastCheckpoint(void) {
    last_checkpoint[sizeof(last_checkpoint) - 1] = 0;
    return last_checkpoint;
}

unsigned char *__real_file_load(const char *path, long *length);

unsigned char *__wrap_file_load(const char *path, long *length) {
    renfsCheckpoint("read", path);
    unsigned char *data = __real_file_load(path, length);
    renfsCheckpoint("read done", path);
    return data;
}
