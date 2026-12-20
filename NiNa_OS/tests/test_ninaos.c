#include "ninaos/board.h"
#include "ninaos/time.h"
#include "ninaos/uart.h"
#include "ninaos/vm.h"
#include "ninaos/shell.h"
#include "ninaos/framebuffer.h"
#include "ninaos/syscall.h"
#include "ninaos/ab.h"

#include <stdio.h>
#include <string.h>

static unsigned failures;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, \
                    #condition);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

typedef struct TestHal {
    uint8_t uart_output[1024];
    size_t uart_output_length;
    uint8_t uart_input[256];
    size_t uart_input_length;
    size_t uart_input_position;
    NinaOsStatus read_status;
    bool led_states[8];
    size_t led_count;
    unsigned reset_count;
    unsigned cache_count;
    void *last_cache_buffer;
    size_t last_cache_length;
} TestHal;

static NinaOsStatus fake_led(void *opaque, bool on)
{
    TestHal *fake = opaque;
    if (fake->led_count >= 8) {
        return NINAOS_ERR_LIMIT;
    }
    fake->led_states[fake->led_count++] = on;
    return NINAOS_OK;
}

static NinaOsStatus fake_uart_write(void *opaque, const uint8_t *data,
                                    size_t length)
{
    TestHal *fake = opaque;
    if (length > sizeof(fake->uart_output) - fake->uart_output_length) {
        return NINAOS_ERR_LIMIT;
    }
    if (length != 0) {
        memcpy(fake->uart_output + fake->uart_output_length, data, length);
        fake->uart_output_length += length;
    }
    return NINAOS_OK;
}

static NinaOsStatus fake_uart_read(void *opaque, uint8_t *data,
                                   size_t capacity, size_t *length)
{
    TestHal *fake = opaque;
    size_t remaining;
    size_t count;
    if (fake->read_status != NINAOS_OK) {
        return fake->read_status;
    }
    remaining = fake->uart_input_length - fake->uart_input_position;
    count = remaining < capacity ? remaining : capacity;
    if (count != 0) {
        memcpy(data, fake->uart_input + fake->uart_input_position, count);
        fake->uart_input_position += count;
    }
    *length = count;
    return NINAOS_OK;
}

static NinaOsStatus fake_reset(void *opaque)
{
    TestHal *fake = opaque;
    fake->reset_count++;
    return NINAOS_OK;
}

static NinaOsStatus fake_cache_sync(void *opaque, void *buffer, size_t length)
{
    TestHal *fake = opaque;
    fake->cache_count++;
    fake->last_cache_buffer = buffer;
    fake->last_cache_length = length;
    return NINAOS_OK;
}

static void init_fake_hal(TestHal *fake, NinaOsHal *hal)
{
    *fake = (TestHal){0};
    *hal = (NinaOsHal){0};
    hal->ctx = fake;
    hal->led_write = fake_led;
    hal->uart_write = fake_uart_write;
    hal->uart_read = fake_uart_read;
    hal->reset = fake_reset;
    hal->cache_sync = fake_cache_sync;
}

static void test_common(void)
{
    uint32_t u32 = 0;
    size_t size = 0;
    uint8_t bytes[8];
    CHECK(!ninaos_add_u32(UINT32_MAX, 1, &u32));
    CHECK(ninaos_add_u32(2, 3, &u32) && u32 == 5);
    CHECK(!ninaos_mul_u32(UINT32_MAX, 2, &u32));
    CHECK(ninaos_align_up_u32(33, 4, &u32) && u32 == 36);
    CHECK(!ninaos_align_up_u32(UINT32_MAX, 4, &u32));
    CHECK(!ninaos_align_up_u32(4, 0, &u32));
    CHECK(!ninaos_align_up_u32(4, 3, &u32));
    CHECK(!ninaos_align_up_u32(4, 4, NULL));
    CHECK(!ninaos_add_size(SIZE_MAX, 1, &size));
    CHECK(!ninaos_mul_size(SIZE_MAX, 2, &size));
    ninaos_write_le64(bytes, UINT64_C(0x0102030405060708));
    CHECK(ninaos_read_le64(bytes) == UINT64_C(0x0102030405060708));
    ninaos_write_le32(bytes, UINT32_C(0x80000000));
    CHECK(ninaos_read_le_i32(bytes) == INT32_MIN);
    ninaos_write_le32(bytes, UINT32_MAX);
    CHECK(ninaos_read_le_i32(bytes) == -1);
}

static void test_board(void)
{
    TestHal fake;
    NinaOsHal hal;
    NinaOsBoard board;
    init_fake_hal(&fake, &hal);
    CHECK(ninaos_board_init(&board, &hal) == NINAOS_OK);
    CHECK(ninaos_board_bringup(&board) == NINAOS_OK);
    CHECK(fake.led_count == 2 && fake.led_states[0] && !fake.led_states[1]);
    CHECK(fake.uart_output_length == 6);
    CHECK(memcmp(fake.uart_output, "hello\n", 6) == 0);
    CHECK(!board.led_on);
}

typedef struct StepContext {
    NinaOsScheduler *scheduler;
    int log[32];
    size_t log_count;
    int sleep_id;
    NinaOsStatus sleep_status;
    int yield_id;
    NinaOsStatus yield_status;
    int terminate_id;
    NinaOsStatus terminate_status;
} StepContext;

static void test_task_step(NinaOsTask *task, void *opaque)
{
    StepContext *ctx = opaque;
    if (ctx->log_count < 32) {
        ctx->log[ctx->log_count++] = (int)task->id;
    }
    if ((int)task->id == ctx->sleep_id) {
        ctx->sleep_status = time_sleep_ms(ctx->scheduler, 1, 2);
    }
    if ((int)task->id == ctx->yield_id) {
        ctx->yield_status = scheduler_yield(ctx->scheduler);
    }
    if ((int)task->id == ctx->terminate_id) {
        ctx->terminate_status = scheduler_terminate_current(ctx->scheduler);
    }
}

static void test_scheduler(void)
{
    NinaOsScheduler scheduler;
    StepContext ctx = {0};
    NinaOsTaskSnapshot snapshots[NINAOS_MAX_TASKS];
    size_t count = 0;
    size_t i;
    ctx.scheduler = &scheduler;
    CHECK(scheduler_init(&scheduler) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 1) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 2) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 1) == NINAOS_ERR_INVALID);
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(ctx.log_count == 3 && ctx.log[0] == 1 && ctx.log[1] == 2 &&
          ctx.log[2] == 1);
    CHECK(scheduler_snapshot(&scheduler, snapshots, NINAOS_MAX_TASKS,
                             &count) == NINAOS_OK);
    CHECK(count == 2);
    CHECK(scheduler_snapshot(&scheduler, NULL, 0, &count) ==
          NINAOS_ERR_LIMIT && count == 2);
    CHECK(scheduler_snapshot(&scheduler, snapshots, 1, &count) ==
          NINAOS_ERR_LIMIT && count == 2);
    CHECK(snapshots[0].slot == 0 && snapshots[0].current);
    CHECK(snapshots[1].slot == 1 && !snapshots[1].current);
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        if (scheduler.tasks[i].used) {
            CHECK(scheduler.tasks[i].stack_pointer % _Alignof(uint64_t) == 0);
        }
    }
    CHECK(scheduler_remove_task(&scheduler, 1) == NINAOS_ERR_STATE);
    CHECK(scheduler_remove_task(&scheduler, 2) == NINAOS_OK);

    {
        NinaOsScheduler full;
        CHECK(scheduler_init(&full) == NINAOS_OK);
        for (i = 0; i < NINAOS_MAX_TASKS; i++) {
            CHECK(scheduler_add_task(&full, (uint32_t)i + 1) == NINAOS_OK);
        }
        CHECK(scheduler_add_task(&full, 99) == NINAOS_ERR_LIMIT);
    }
    {
        NinaOsScheduler idle;
        CHECK(scheduler_init(&idle) == NINAOS_OK);
        CHECK(scheduler_step(&idle, test_task_step, &ctx) == NINAOS_OK);
        CHECK(idle.idle_active && idle.current == NINAOS_NO_TASK);
    }
    {
        NinaOsScheduler controlled;
        StepContext controlled_ctx = {0};
        NinaOsTaskSnapshot controlled_snapshots[NINAOS_MAX_TASKS];
        size_t controlled_count = 0;
        controlled_ctx.scheduler = &controlled;
        controlled_ctx.yield_id = 1;
        controlled_ctx.terminate_id = 2;
        CHECK(scheduler_init(&controlled) == NINAOS_OK);
        CHECK(scheduler_add_task(&controlled, 1) == NINAOS_OK);
        CHECK(scheduler_add_task(&controlled, 2) == NINAOS_OK);
        CHECK(scheduler_step(&controlled, test_task_step, &controlled_ctx) ==
              NINAOS_OK);
        CHECK(controlled_ctx.yield_status == NINAOS_OK);
        CHECK(scheduler_step(&controlled, test_task_step, &controlled_ctx) ==
              NINAOS_OK);
        CHECK(controlled_ctx.terminate_status == NINAOS_OK);
        CHECK(controlled.tasks[1].state == NINAOS_TASK_TERMINATED);
        CHECK(scheduler_step(&controlled, test_task_step, &controlled_ctx) ==
              NINAOS_OK);
        CHECK(controlled_ctx.log_count == 3 && controlled_ctx.log[0] == 1 &&
              controlled_ctx.log[1] == 2 && controlled_ctx.log[2] == 1);
        CHECK(scheduler_snapshot(&controlled, controlled_snapshots,
                                 NINAOS_MAX_TASKS, &controlled_count) ==
              NINAOS_OK);
        CHECK(controlled_count == 2 &&
              controlled_snapshots[1].state == NINAOS_TASK_TERMINATED);
        CHECK(scheduler_remove_task(&controlled, 2) == NINAOS_OK);
        CHECK(scheduler_add_task(&controlled, 3) == NINAOS_OK);
    }
    {
        NinaOsScheduler irq;
        CHECK(scheduler_init(&irq) == NINAOS_OK);
        CHECK(scheduler_add_task(&irq, 1) == NINAOS_OK);
        CHECK(scheduler_irq_enter(&irq) == NINAOS_OK);
        CHECK(scheduler_irq_enter(&irq) == NINAOS_ERR_STATE);
        CHECK(scheduler_add_task(&irq, 2) == NINAOS_ERR_STATE);
        CHECK(scheduler_remove_task(&irq, 1) == NINAOS_ERR_STATE);
        CHECK(scheduler_on_tick(&irq) == NINAOS_OK && irq.tick == 1);
        CHECK(scheduler_irq_exit(&irq) == NINAOS_OK);
        CHECK(scheduler_on_tick(&irq) == NINAOS_ERR_STATE);
        irq.tick = UINT64_MAX;
        CHECK(scheduler_irq_enter(&irq) == NINAOS_OK);
        CHECK(scheduler_on_tick(&irq) == NINAOS_ERR_OVERFLOW);
        CHECK(scheduler_irq_exit(&irq) == NINAOS_OK);
    }
}

static void test_time_queue_uart(void)
{
    NinaOsScheduler scheduler;
    StepContext ctx = {0};
    uint64_t uptime = 0;
    NinaOsQueue queue;
    uint8_t byte = 0;
    TestHal fake;
    NinaOsHal hal;
    NinaOsUart uart;
    uint8_t output[8];
    size_t output_length = 0;

    ctx.scheduler = &scheduler;
    ctx.sleep_id = 1;
    CHECK(scheduler_init(&scheduler) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 1) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 2) == NINAOS_OK);
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(ctx.sleep_status == NINAOS_OK);
    CHECK(scheduler.tasks[0].state == NINAOS_TASK_SLEEPING);
    CHECK(scheduler_sleep_current(&scheduler, scheduler.tick + 1) ==
          NINAOS_ERR_STATE);
    CHECK(scheduler_terminate_current(&scheduler) == NINAOS_ERR_STATE);
    CHECK(time_sleep_ms(&scheduler, 1, 0) == NINAOS_ERR_STATE);
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(ctx.log[1] == 2);
    CHECK(scheduler_irq_enter(&scheduler) == NINAOS_OK);
    CHECK(scheduler_on_tick(&scheduler) == NINAOS_OK);
    CHECK(scheduler_on_tick(&scheduler) == NINAOS_OK);
    CHECK(scheduler_irq_exit(&scheduler) == NINAOS_OK);
    CHECK(scheduler.tasks[0].state == NINAOS_TASK_READY);
    ctx.sleep_id = 0;
    CHECK(scheduler_step(&scheduler, test_task_step, &ctx) == NINAOS_OK);
    CHECK(ctx.log[2] == 1);
    CHECK(time_uptime_ms(&scheduler, 1, &uptime) == NINAOS_OK && uptime == 2);
    scheduler.tick = 2500;
    CHECK(time_uptime_ms(&scheduler, 1000, &uptime) == NINAOS_OK &&
          uptime == 2);
    CHECK(time_sleep_ms(&scheduler, 1, 0) == NINAOS_OK);
    ctx.sleep_id = 1;
    scheduler.tick = 1000;
    CHECK(time_sleep_ms(&scheduler, 1000, UINT64_MAX) == NINAOS_ERR_OVERFLOW);
    scheduler.tick = UINT64_MAX;
    CHECK(time_sleep_ms(&scheduler, 1, 1) == NINAOS_ERR_OVERFLOW);

    {
        NinaOsScheduler zero;
        CHECK(scheduler_init(&zero) == NINAOS_OK);
        CHECK(time_sleep_ms(&zero, 1, 0) == NINAOS_ERR_STATE);
        CHECK(time_sleep_ms(&zero, 1, 1) == NINAOS_ERR_STATE);
        CHECK(scheduler_add_task(&zero, 1) == NINAOS_OK);
        CHECK(scheduler_irq_enter(&zero) == NINAOS_OK);
        CHECK(time_sleep_ms(&zero, 1, 0) == NINAOS_ERR_STATE);
        CHECK(time_sleep_ms(&zero, 1, 1) == NINAOS_ERR_STATE);
        CHECK(scheduler_irq_exit(&zero) == NINAOS_OK);
    }

    CHECK(queue_init(&queue, 0) == NINAOS_ERR_INVALID);
    CHECK(queue_init(&queue, NINAOS_QUEUE_CAPACITY_MAX + 1) ==
          NINAOS_ERR_INVALID);
    CHECK(queue_init(&queue, 3) == NINAOS_OK);
    CHECK(queue_push(&queue, 1) == NINAOS_OK);
    CHECK(queue_push(&queue, 2) == NINAOS_OK);
    CHECK(queue_push(&queue, 3) == NINAOS_OK);
    CHECK(queue_push(&queue, 4) == NINAOS_ERR_LIMIT);
    CHECK(queue.dropped == 1);
    CHECK(queue_pop(&queue, &byte) == NINAOS_OK && byte == 1);
    CHECK(queue_pop(&queue, &byte) == NINAOS_OK && byte == 2);
    CHECK(queue_push(&queue, 4) == NINAOS_OK);
    CHECK(queue_push(&queue, 5) == NINAOS_OK);
    CHECK(queue_pop(&queue, &byte) == NINAOS_OK && byte == 3);
    CHECK(queue_pop(&queue, &byte) == NINAOS_OK && byte == 4);
    CHECK(queue_pop(&queue, &byte) == NINAOS_OK && byte == 5);
    CHECK(queue_pop(&queue, &byte) == NINAOS_ERR_LIMIT);
    queue.count = 1; /* inconsistent with head == tail in a partial queue */
    CHECK(queue_push(&queue, 6) == NINAOS_ERR_STATE);
    CHECK(queue_pop(&queue, &byte) == NINAOS_ERR_INVALID);
    queue.count = 0;

    init_fake_hal(&fake, &hal);
    memcpy(fake.uart_input, "abcdef", 6);
    fake.uart_input_length = 6;
    CHECK(uart_init(&uart, &hal, 3) == NINAOS_OK);
    CHECK(uart_rx_isr(&uart) == NINAOS_OK);
    CHECK(uart.rx.dropped == 3);
    CHECK(uart_read(&uart, output, sizeof(output), &output_length) == NINAOS_OK);
    CHECK(output_length == 3 && memcmp(output, "abc", 3) == 0);
    CHECK(uart_read(&uart, output, sizeof(output), &output_length) == NINAOS_OK);
    CHECK(output_length == 0);
    fake.read_status = NINAOS_ERR_IO;
    CHECK(uart_rx_isr(&uart) == NINAOS_ERR_IO);
    CHECK(uart.framing_errors == 1);
    uart.in_isr = true;
    CHECK(uart_rx_isr(&uart) == NINAOS_ERR_STATE);
    uart.in_isr = false;
}

static size_t build_valid_nbc(uint8_t *out)
{
    static const uint32_t code[14] = {
        NINAOS_NBC2_PUSH_STR, 0,
        NINAOS_NBC2_PRINT,
        NINAOS_NBC2_JMP, 2,
        NINAOS_NBC2_PUSH_NIL,
        NINAOS_NBC2_PRINT,
        NINAOS_NBC2_PUSH_INT, 0,
        NINAOS_NBC2_PUSH_INT, 1,
        NINAOS_NBC2_ADD,
        NINAOS_NBC2_PRINT,
        NINAOS_NBC2_HALT
    };
    size_t i;
    memset(out, 0, NINAOS_NBC2_MAX_FILE_SIZE);
    memcpy(out, "NBC2", 4);
    out[4] = 2;
    out[6] = NINAOS_NBC2_HEADER_SIZE;
    ninaos_write_le32(out + 8, NINAOS_NBC2_ABI_MODEL);
    ninaos_write_le32(out + 12, 0);
    ninaos_write_le32(out + 16, 14);
    ninaos_write_le32(out + 20, 2);
    ninaos_write_le32(out + 24, 1);
    ninaos_write_le32(out + 28, 0);
    ninaos_write_le64(out + 32, 20);
    ninaos_write_le64(out + 40, 22);
    ninaos_write_le32(out + 48, 4);
    memcpy(out + 52, "hey!", 4);
    for (i = 0; i < 14; i++) {
        ninaos_write_le32(out + 56 + i * 4, code[i]);
    }
    return 56 + 14 * 4;
}

static size_t build_negative_jump_nbc(uint8_t *out)
{
    memset(out, 0, 48);
    memcpy(out, "NBC2", 4);
    out[4] = 2;
    out[6] = NINAOS_NBC2_HEADER_SIZE;
    ninaos_write_le32(out + 8, NINAOS_NBC2_ABI_MODEL);
    ninaos_write_le32(out + 16, 4);
    ninaos_write_le32(out + 32, NINAOS_NBC2_PUSH_TRUE);
    ninaos_write_le32(out + 36, NINAOS_NBC2_JMP_IF_FALSE);
    /* next_pc=3, delta=-3 -> instruction boundary 0. */
    ninaos_write_le32(out + 40, UINT32_C(0xfffffffd));
    ninaos_write_le32(out + 44, NINAOS_NBC2_HALT);
    return 48;
}

static size_t build_code_nbc(uint8_t *out, const uint32_t *code,
                             size_t code_words, uint32_t local_count)
{
    size_t i;
    (void)build_valid_nbc(out);
    ninaos_write_le32(out + 16, (uint32_t)code_words);
    ninaos_write_le32(out + 28, local_count);
    for (i = 0; i < code_words; i++) {
        ninaos_write_le32(out + 56 + i * 4, code[i]);
    }
    return 56 + code_words * 4;
}

typedef struct VmCapture {
    char text[32];
    size_t text_length;
    int64_t integers[8];
    size_t integer_count;
    bool booleans[8];
    size_t boolean_count;
    size_t nil_count;
} VmCapture;

static NinaOsStatus capture_vm_output(void *opaque, const NinaOsValue *value)
{
    VmCapture *capture = opaque;
    if (value->tag == NINAOS_VALUE_NIL) {
        capture->nil_count++;
        return NINAOS_OK;
    }
    if (value->tag == NINAOS_VALUE_STRING) {
        if (value->as.string.length > sizeof(capture->text) -
                                      capture->text_length) {
            return NINAOS_ERR_LIMIT;
        }
        memcpy(capture->text + capture->text_length, value->as.string.data,
               value->as.string.length);
        capture->text_length += value->as.string.length;
        return NINAOS_OK;
    }
    if (value->tag == NINAOS_VALUE_INT) {
        if (capture->integer_count >= 8) {
            return NINAOS_ERR_LIMIT;
        }
        capture->integers[capture->integer_count++] = value->as.integer;
        return NINAOS_OK;
    }
    if (value->tag == NINAOS_VALUE_BOOL) {
        if (capture->boolean_count >= 8) {
            return NINAOS_ERR_LIMIT;
        }
        capture->booleans[capture->boolean_count++] = value->as.boolean;
        return NINAOS_OK;
    }
    return NINAOS_ERR_TYPE;
}

static NinaOsStatus init_code_vm(uint8_t *bytes, const uint32_t *code,
                                 size_t code_words, uint32_t local_count,
                                 NinaOsVm *vm, NinaOsNbcImage *image,
                                 VmCapture *capture,
                                 const uint64_t *int_values)
{
    size_t size = build_code_nbc(bytes, code, code_words, local_count);
    NinaOsStatus status;
    if (int_values != NULL) {
        ninaos_write_le64(bytes + 32, int_values[0]);
        ninaos_write_le64(bytes + 40, int_values[1]);
    }
    status = nbc2_validate(bytes, size, image);
    if (status != NINAOS_OK) {
        return status;
    }
    return vm_init(vm, image, capture_vm_output, capture);
}

static void test_nbc_vm(void)
{
    uint8_t bytes[NINAOS_NBC2_MAX_FILE_SIZE];
    uint8_t bad[NINAOS_NBC2_MAX_FILE_SIZE];
    size_t size = build_valid_nbc(bytes);
    NinaOsNbcImage image;
    NinaOsVm vm;
    VmCapture capture = {0};

    CHECK(nbc2_validate(bytes, size, &image) == NINAOS_OK);
    CHECK(vm_init(&vm, &image, capture_vm_output, &capture) == NINAOS_OK);
    CHECK(vm_run(&vm) == NINAOS_OK);
    CHECK(capture.text_length == 4 && memcmp(capture.text, "hey!", 4) == 0);
    CHECK(capture.integer_count == 1 && capture.integers[0] == 42);

    memcpy(bad, bytes, size);
    CHECK(nbc2_validate(bad, size - 1, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    bad[0] = 'X';
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    bad[4] = 1;
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    bad[8] ^= 1;
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    bad[size] = 0;
    CHECK(nbc2_validate(bad, size + 1, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 56 + 4 * 4, 0x7f);
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 56 + 4, 1);
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 56, 99);
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 20, NINAOS_NBC2_MAX_INTS + 1);
    CHECK(nbc2_validate(bad, size, &image) == NINAOS_ERR_LIMIT);

    /* Structurally valid code may still fail at runtime on stack underflow. */
    size = build_valid_nbc(bad);
    ninaos_write_le32(bad + 16, 2);
    ninaos_write_le32(bad + 56, NINAOS_NBC2_PRINT);
    ninaos_write_le32(bad + 60, NINAOS_NBC2_HALT);
    size = 56 + 2 * 4;
    CHECK(nbc2_validate(bad, size, &image) == NINAOS_OK);
    {
        VmCapture underflow_capture = {0};
        NinaOsVm underflow_vm;
        CHECK(vm_init(&underflow_vm, &image, capture_vm_output,
                      &underflow_capture) == NINAOS_OK);
        CHECK(vm_run(&underflow_vm) == NINAOS_ERR_INVALID);
        CHECK(underflow_capture.text_length == 0 &&
              underflow_capture.integer_count == 0);
        CHECK(vm_run(&underflow_vm) == NINAOS_ERR_STATE);
    }

    /* A negative relative delta is decoded as a signed word, not as a large
     * unsigned offset.  The true condition skips the backward branch. */
    {
        uint8_t jump_bytes[48];
        NinaOsNbcImage jump_image;
        NinaOsVm jump_vm;
        VmCapture jump_capture = {0};
        size = build_negative_jump_nbc(jump_bytes);
        CHECK(nbc2_validate(jump_bytes, size, &jump_image) == NINAOS_OK);
        CHECK(vm_init(&jump_vm, &jump_image, capture_vm_output,
                      &jump_capture) == NINAOS_OK);
        CHECK(vm_run(&jump_vm) == NINAOS_OK);
    }

    /* Equality is total across tags; ordering remains type-checked. */
    size = build_valid_nbc(bad);
    ninaos_write_le32(bad + 16, 6);
    ninaos_write_le32(bad + 56, NINAOS_NBC2_PUSH_INT);
    ninaos_write_le32(bad + 60, 0);
    ninaos_write_le32(bad + 64, NINAOS_NBC2_PUSH_TRUE);
    ninaos_write_le32(bad + 68, NINAOS_NBC2_EQ);
    ninaos_write_le32(bad + 72, NINAOS_NBC2_PRINT);
    ninaos_write_le32(bad + 76, NINAOS_NBC2_HALT);
    size = 56 + 6 * 4;
    CHECK(nbc2_validate(bad, size, &image) == NINAOS_OK);
    {
        VmCapture equality_capture = {0};
        NinaOsVm equality_vm;
        CHECK(vm_init(&equality_vm, &image, capture_vm_output,
                      &equality_capture) == NINAOS_OK);
        CHECK(vm_run(&equality_vm) == NINAOS_OK);
        CHECK(equality_capture.boolean_count == 1 &&
              !equality_capture.booleans[0]);

        ninaos_write_le32(bad + 68, NINAOS_NBC2_LT);
        CHECK(vm_init(&equality_vm, &image, capture_vm_output,
                      &equality_capture) == NINAOS_OK);
        CHECK(vm_run(&equality_vm) == NINAOS_ERR_TYPE);
    }
}

static void test_nbc_loader_negative(void)
{
    uint8_t bytes[NINAOS_NBC2_MAX_FILE_SIZE];
    uint8_t bad[NINAOS_NBC2_MAX_FILE_SIZE];
    uint8_t oversized[NINAOS_NBC2_MAX_FILE_SIZE + 1];
    const size_t valid_size = build_valid_nbc(bytes);
    NinaOsNbcImage image;
    size_t size;

    size = valid_size;
    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 48, 3);
    bad[55] = 0;
    CHECK(nbc2_validate(bad, size, &image) == NINAOS_OK);
    bad[55] = 1;
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);

    memcpy(bad, bytes, size);
    ninaos_write_le32(bad + 48, NINAOS_NBC2_MAX_STRING_BYTES + 1);
    CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);

    {
        static const uint32_t code[] = {
            NINAOS_NBC2_LOAD_LOCAL, 1, NINAOS_NBC2_HALT
        };
        size = build_code_nbc(bad, code, sizeof code / sizeof code[0], 1);
        CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_NIL, NINAOS_NBC2_HALT, NINAOS_NBC2_PUSH_NIL
        };
        size = build_code_nbc(bad, code, sizeof code / sizeof code[0], 0);
        CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_NIL, NINAOS_NBC2_PUSH_NIL
        };
        size = build_code_nbc(bad, code, sizeof code / sizeof code[0], 0);
        CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_JMP, UINT32_MAX, NINAOS_NBC2_HALT
        };
        size = build_code_nbc(bad, code, sizeof code / sizeof code[0], 0);
        CHECK(nbc2_validate(bad, size, &image) != NINAOS_OK);
    }

    (void)build_valid_nbc(oversized);
    oversized[NINAOS_NBC2_MAX_FILE_SIZE] = 0;
    CHECK(nbc2_validate(oversized, NINAOS_NBC2_MAX_FILE_SIZE + 1, &image) ==
          NINAOS_ERR_LIMIT);
}

static void test_vm_features(void)
{
    uint8_t bytes[NINAOS_NBC2_MAX_FILE_SIZE];
    NinaOsNbcImage image;
    NinaOsVm vm;
    VmCapture capture;

    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_NIL, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_PUSH_FALSE, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.nil_count == 1 && capture.boolean_count == 1 &&
              !capture.booleans[0]);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0,
            NINAOS_NBC2_STORE_LOCAL, 0,
            NINAOS_NBC2_LOAD_LOCAL, 0,
            NINAOS_NBC2_PRINT, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 1,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.integer_count == 1 && capture.integers[0] == 20);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_LOAD_LOCAL, 0, NINAOS_NBC2_PRINT, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 1,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.nil_count == 1);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_SUB, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_MUL, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_PUSH_INT, 1, NINAOS_NBC2_PUSH_INT, 0,
            NINAOS_NBC2_DIV, NINAOS_NBC2_PRINT, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.integer_count == 3 && capture.integers[0] == -2 &&
              capture.integers[1] == 440 && capture.integers[2] == 1);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_LT, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_PUSH_TRUE, NINAOS_NBC2_PUSH_FALSE,
            NINAOS_NBC2_LT, NINAOS_NBC2_PRINT, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.boolean_count == 2 && capture.booleans[0] &&
              !capture.booleans[1]);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_FALSE, NINAOS_NBC2_JMP_IF_FALSE, 3,
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PRINT,
            NINAOS_NBC2_PUSH_TRUE, NINAOS_NBC2_PRINT, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_OK);
        CHECK(capture.integer_count == 0 && capture.boolean_count == 1 &&
              capture.booleans[0]);
    }
    {
        uint32_t code[2 * (NINAOS_VM_MAX_STACK + 1) + 1];
        size_t i;
        for (i = 0; i <= NINAOS_VM_MAX_STACK; i++) {
            code[2 * i] = NINAOS_NBC2_PUSH_INT;
            code[2 * i + 1] = 0;
        }
        code[2 * (NINAOS_VM_MAX_STACK + 1)] = NINAOS_NBC2_HALT;
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_LIMIT);
        CHECK(vm.sp == NINAOS_VM_MAX_STACK && vm.failed);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_JMP, UINT32_C(0xfffffffe), NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_LIMIT);
        CHECK(vm.steps == NINAOS_VM_MAX_STEPS && vm.failed);
        CHECK(vm_run(&vm) == NINAOS_ERR_STATE);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_ADD, NINAOS_NBC2_HALT
        };
        const uint64_t ints[] = {(uint64_t)INT64_MAX, UINT64_C(1)};
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, ints) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_OVERFLOW);
        CHECK(vm_run(&vm) == NINAOS_ERR_STATE);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_DIV, NINAOS_NBC2_HALT
        };
        const uint64_t ints[] = {20, 0};
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, ints) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_INVALID);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_INT, 1,
            NINAOS_NBC2_DIV, NINAOS_NBC2_HALT
        };
        const uint64_t ints[] = {UINT64_C(0x8000000000000000), UINT64_MAX};
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, ints) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_OVERFLOW);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_PUSH_INT, 0, NINAOS_NBC2_PUSH_TRUE,
            NINAOS_NBC2_ADD, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 0,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_TYPE);
    }
    {
        static const uint32_t code[] = {
            NINAOS_NBC2_STORE_LOCAL, 0, NINAOS_NBC2_HALT
        };
        capture = (VmCapture){0};
        CHECK(init_code_vm(bytes, code, sizeof code / sizeof code[0], 1,
                           &vm, &image, &capture, NULL) == NINAOS_OK);
        CHECK(vm_run(&vm) == NINAOS_ERR_INVALID);
    }
}

static void test_shell(void)
{
    TestHal fake;
    NinaOsHal hal;
    NinaOsScheduler scheduler;
    NinaOsShell shell;
    NinaOsShell user;
    char long_line[200];
    size_t i;
    init_fake_hal(&fake, &hal);
    CHECK(scheduler_init(&scheduler) == NINAOS_OK);
    CHECK(scheduler_add_task(&scheduler, 1) == NINAOS_OK);
    CHECK(shell_init(&shell, &scheduler, &hal, true) == NINAOS_OK);
    CHECK(shell_execute(&shell, "poke 1 165", sizeof("poke 1 165") - 1) ==
          NINAOS_OK);
    CHECK(shell.memory[1] == 165);
    CHECK(shell_execute(&shell, "peek 1", sizeof("peek 1") - 1) == NINAOS_OK);
    fake.uart_output_length = 0;
    CHECK(shell_execute(&shell, "ps", sizeof("ps") - 1) == NINAOS_OK);
    {
        static const char expected[] = "ps 1\n1 ready 0 0 0 0\n";
        CHECK(fake.uart_output_length == sizeof(expected) - 1);
        CHECK(memcmp(fake.uart_output, expected, sizeof(expected) - 1) == 0);
    }
    CHECK(shell_execute(&shell, "mount", sizeof("mount") - 1) ==
          NINAOS_ERR_UNSUPPORTED);
    CHECK(shell_execute(&shell, "reboot", sizeof("reboot") - 1) == NINAOS_OK);
    CHECK(fake.reset_count == 1);
    CHECK(shell_execute(&shell, "peek 256", sizeof("peek 256") - 1) ==
          NINAOS_ERR_LIMIT);
    CHECK(shell_execute(&shell, "poke 0 256", sizeof("poke 0 256") - 1) ==
          NINAOS_ERR_LIMIT);
    CHECK(shell.memory[0] == 0);
    CHECK(shell_execute(&shell, "unknown", sizeof("unknown") - 1) ==
          NINAOS_ERR_INVALID);
    CHECK(shell_execute(&shell, "help extra", sizeof("help extra") - 1) ==
          NINAOS_ERR_INVALID);
    CHECK(shell_execute(&shell, "ps extra", sizeof("ps extra") - 1) ==
          NINAOS_ERR_INVALID);
    CHECK(shell_execute(&shell, "reboot extra", sizeof("reboot extra") - 1) ==
          NINAOS_ERR_INVALID);
    CHECK(fake.reset_count == 1);
    CHECK(shell_execute(&shell, "peek nope", sizeof("peek nope") - 1) ==
          NINAOS_ERR_INVALID);

    CHECK(shell_init(&user, &scheduler, &hal, false) == NINAOS_OK);
    CHECK(shell_execute(&user, "poke 1 2", sizeof("poke 1 2") - 1) ==
          NINAOS_ERR_PERMISSION);
    CHECK(user.memory[1] == 0);
    CHECK(shell_execute(&user, "peek 1", sizeof("peek 1") - 1) ==
          NINAOS_ERR_PERMISSION);
    CHECK(shell_execute(&user, "reboot", sizeof("reboot") - 1) ==
          NINAOS_ERR_PERMISSION);
    CHECK(fake.reset_count == 1);

    memset(long_line, 'a', sizeof(long_line));
    for (i = 0; i < sizeof(long_line); i++) {
        CHECK(shell_feed_byte(&shell, (uint8_t)long_line[i]) == NINAOS_OK);
    }
    CHECK(shell_feed_byte(&shell, '\n') == NINAOS_ERR_LIMIT);
    for (i = 0; i < sizeof("help\n") - 1; i++) {
        CHECK(shell_feed_byte(&shell, (uint8_t)"help\n"[i]) == NINAOS_OK);
    }
}

static void test_framebuffer(void)
{
    NinaOsDisplayConfig config = {40, 14, 2, 5, 7, false};
    uint8_t storage[40 * 14 * 2];
    NinaOsFramebuffer framebuffer;
    TestHal fake;
    NinaOsHal hal;
    NinaOsDisplayConfig double_config = {10, 7, 2, 5, 7, true};
    uint8_t double_storage[10 * 7 * 2 * 2];
    NinaOsFramebuffer double_framebuffer;
    NinaOsDisplayConfig huge = {UINT32_MAX, UINT32_MAX, 4, 5, 7, false};
    size_t frame_size = 0;
    size_t total_size = 0;
    size_t i;
    bool first_nonzero = false;
    bool second_nonzero = false;

    init_fake_hal(&fake, &hal);
    CHECK(framebuffer_init(&framebuffer, &config, storage, sizeof(storage)) ==
          NINAOS_OK);
    CHECK(framebuffer.frame_size == sizeof(storage));
    CHECK(framebuffer_draw_text(&framebuffer, "NINA/OS>", 8) == NINAOS_OK);
    CHECK(framebuffer_sync(&framebuffer, &hal) == NINAOS_OK);
    CHECK(fake.cache_count == 1 && fake.last_cache_length == sizeof(storage));
    CHECK(framebuffer_draw_text(&framebuffer, "\n", 1) == NINAOS_OK);
    CHECK(framebuffer_draw_text(&framebuffer, "N", 1) == NINAOS_OK);
    CHECK(framebuffer_draw_text(&framebuffer, "\n", 1) == NINAOS_ERR_LIMIT);
    CHECK(framebuffer.cursor_x == 5 && framebuffer.cursor_y == 7);
    CHECK(framebuffer_clear(&framebuffer) == NINAOS_OK);
    CHECK(framebuffer_draw_text(&framebuffer, "N", 1) == NINAOS_OK);
    CHECK(framebuffer_draw_text(&framebuffer, "\t", 1) ==
          NINAOS_ERR_UNSUPPORTED);

    CHECK(framebuffer_init(&double_framebuffer, &double_config, double_storage,
                           sizeof(double_storage)) == NINAOS_OK);
    CHECK(double_framebuffer.total_size == 2 * double_framebuffer.frame_size);
    CHECK(framebuffer_draw_text(&double_framebuffer, "N", 1) == NINAOS_OK);
    CHECK(framebuffer_sync(&double_framebuffer, &hal) == NINAOS_OK);
    CHECK(double_framebuffer.second_active);
    CHECK(framebuffer_draw_text(&double_framebuffer, "I", 1) == NINAOS_OK);
    for (i = 0; i < double_framebuffer.frame_size; i++) {
        first_nonzero = first_nonzero || double_storage[i] != 0;
        second_nonzero = second_nonzero ||
                         double_storage[double_framebuffer.frame_size + i] != 0;
    }
    CHECK(first_nonzero && second_nonzero);
    CHECK(framebuffer_measure(&huge, &frame_size, &total_size) ==
          NINAOS_ERR_OVERFLOW);
    {
        NinaOsDisplayConfig wrap_config = {10, 7, 2, 5, 7, false};
        uint8_t wrap_storage[10 * 7 * 2];
        NinaOsFramebuffer wrap;
        CHECK(framebuffer_init(&wrap, &wrap_config, wrap_storage,
                               sizeof(wrap_storage)) == NINAOS_OK);
        CHECK(framebuffer_draw_text(&wrap, "NN", 2) == NINAOS_OK);
        CHECK(framebuffer_draw_text(&wrap, "N", 1) == NINAOS_ERR_LIMIT);
        CHECK(wrap.cursor_x == 10 && wrap.cursor_y == 0);
        CHECK(framebuffer_clear(&wrap) == NINAOS_OK);
        CHECK(framebuffer_draw_text(&wrap, "N", 1) == NINAOS_OK);
    }
}

static unsigned handler_calls;

static NinaOsStatus test_syscall_handler(void *opaque,
                                         const NinaOsSyscallRequest *request)
{
    (void)opaque;
    (void)request;
    handler_calls++;
    return NINAOS_OK;
}

static void test_syscall(void)
{
    NinaOsSyscallEntry table[2];
    NinaOsSyscallRequest request = {0};
    NinaOsPmpRegion regions[2];
    table[0] = (NinaOsSyscallEntry){1, NINAOS_CAP_UART_WRITE,
                                    test_syscall_handler};
    table[1] = (NinaOsSyscallEntry){2, NINAOS_CAP_POKE,
                                    test_syscall_handler};
    handler_calls = 0;
    CHECK(pmp_configure(NULL, 0, 0, false) == NINAOS_ERR_UNSUPPORTED);
    request.call = 1;
    request.object_valid = true;
    request.buffer_offset = 10;
    request.buffer_length = 20;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_USER,
                           NINAOS_CAP_UART_WRITE, NULL) == NINAOS_OK);
    CHECK(handler_calls == 1);
    request.call = 2;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_USER,
                           NINAOS_CAP_UART_WRITE, NULL) ==
          NINAOS_ERR_PERMISSION);
    CHECK(handler_calls == 1);
    request.object_valid = false;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_USER,
                           NINAOS_CAP_POKE, NULL) == NINAOS_ERR_STATE);
    CHECK(handler_calls == 1);
    request.object_valid = true;
    request.call = 99;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_USER,
                           NINAOS_CAP_POKE, NULL) == NINAOS_ERR_PERMISSION);
    request.call = 1;
    request.buffer_offset = 250;
    request.buffer_length = 10;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_USER,
                           NINAOS_CAP_UART_WRITE, NULL) == NINAOS_ERR_INVALID);
    CHECK(handler_calls == 1);
    request.buffer_offset = 0;
    request.buffer_length = 0;
    request.call = 2;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_KERNEL, 0, NULL) ==
          NINAOS_OK);
    CHECK(handler_calls == 2);

    request.call = 1;
    table[1].call = 1;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_KERNEL, 0,
                           NULL) == NINAOS_ERR_INVALID);
    table[1].call = 2;
    table[0].handler = NULL;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_KERNEL, 0,
                           NULL) == NINAOS_ERR_INVALID);
    table[0].handler = test_syscall_handler;
    table[0].required_capability = 0x20;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_KERNEL, 0,
                           NULL) == NINAOS_ERR_INVALID);
    table[0].required_capability = NINAOS_CAP_UART_WRITE;
    table[0].call = 0;
    CHECK(syscall_dispatch(table, 2, &request, NINAOS_RING_KERNEL, 0,
                           NULL) == NINAOS_ERR_INVALID);
    table[0].call = 1;
    CHECK(syscall_dispatch(table, 2, &request, (NinaOsRing)99, 0, NULL) ==
          NINAOS_ERR_INVALID);
    CHECK(syscall_dispatch(table, NINAOS_SYSCALL_MAX_CALLS + 1, &request,
                           NINAOS_RING_KERNEL, 0, NULL) == NINAOS_ERR_INVALID);
    CHECK(syscall_dispatch(table, 0, &request, NINAOS_RING_KERNEL, 0,
                           NULL) == NINAOS_ERR_INVALID);
    CHECK(handler_calls == 2);

    regions[0] = (NinaOsPmpRegion){0, 0x1000, NINAOS_PMP_READ |
                                           NINAOS_PMP_EXEC};
    regions[1] = (NinaOsPmpRegion){0x2000, 0x1000, NINAOS_PMP_READ};
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_OK);
    CHECK(pmp_configure(regions, 2, 0, false) == NINAOS_ERR_UNSUPPORTED);
    regions[1].base = 0x800;
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_ERR_INVALID);
    regions[1].base = 0x2000;
    regions[0].permissions |= NINAOS_PMP_WRITE;
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_ERR_PERMISSION);
    regions[0].permissions = NINAOS_PMP_READ | NINAOS_PMP_EXEC;
    regions[0].length = 0;
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_ERR_INVALID);
    regions[0].length = 0x1000;
    regions[1].permissions = 0x8;
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_ERR_INVALID);
    regions[1].permissions = NINAOS_PMP_READ;
    CHECK(pmp_configure(regions, NINAOS_PMP_MAX_REGIONS + 1, 0, true) ==
          NINAOS_ERR_INVALID);
    CHECK(pmp_configure(regions, 2, 2, true) == NINAOS_ERR_INVALID);
    regions[0].base = UINT32_MAX;
    regions[0].length = 2;
    CHECK(pmp_configure(regions, 2, 0, true) == NINAOS_ERR_OVERFLOW);
}

static void test_ab(void)
{
    uint8_t image_a[] = {1, 2, 3, 4};
    uint8_t image_b[] = {5, 6, 7, 8};
    uint8_t image_new[] = {9, 10};
    NinaOsAbLayout layout;
    NinaOsAb ab;
    NinaOsAb corrupt;
    NinaOsAb interrupted;
    NinaOsAb empty;
    NinaOsAbMetadata metadata = {0};
    NinaOsAbMetadata decoded = {0};
    uint8_t encoded[NINAOS_AB_METADATA_SIZE];

    CHECK(ab_layout_init(&layout, 1024 * 1024, 4096, 128, 0, 256, 4) ==
          NINAOS_OK);
    CHECK(layout.slot_size == 256);
    CHECK(ab_layout_init(&layout, 100, 90, 100, 0, 256, 4) != NINAOS_OK);
    CHECK(ab_layout_init(&layout, 1024 * 1024, 4096, 128, 0, 384, 4) ==
          NINAOS_ERR_INVALID);
    CHECK(ab_layout_init(&layout, 1024 * 1024, 4096, 128, 0, 256, 4) ==
          NINAOS_OK);
    CHECK(ab_layout_init(&layout, UINT32_MAX, 1, UINT32_MAX, 0, 256, 4) ==
          NINAOS_ERR_OVERFLOW);
    CHECK(ab_layout_init(&layout, 1024 * 1024, 4096, 128, 0, 256, 4) ==
          NINAOS_OK);

    metadata.generation = 7;
    metadata.image_size = sizeof(image_a);
    metadata.image_crc = ninaos_crc32(image_a, sizeof(image_a));
    metadata.state = NINAOS_AB_VALID;
    CHECK(ab_metadata_encode(&metadata, encoded) == NINAOS_OK);
    CHECK(ab_metadata_decode(encoded, &decoded) == NINAOS_OK);
    CHECK(decoded.generation == 7 && decoded.image_size == sizeof(image_a) &&
          decoded.image_crc == metadata.image_crc &&
          decoded.state == NINAOS_AB_VALID);
    encoded[10] ^= 1;
    CHECK(ab_metadata_decode(encoded, &decoded) != NINAOS_OK);
    CHECK(ab_metadata_encode(&metadata, encoded) == NINAOS_OK);
    encoded[0] ^= 1;
    ninaos_write_le32(encoded + 28, ninaos_crc32(encoded, 28));
    CHECK(ab_metadata_decode(encoded, &decoded) != NINAOS_OK);
    CHECK(ab_metadata_encode(&metadata, encoded) == NINAOS_OK);
    encoded[25] = 1;
    ninaos_write_le32(encoded + 28, ninaos_crc32(encoded, 28));
    CHECK(ab_metadata_decode(encoded, &decoded) != NINAOS_OK);
    CHECK(ab_metadata_encode(&metadata, encoded) == NINAOS_OK);
    encoded[24] = NINAOS_AB_ROLLED_BACK + 1;
    ninaos_write_le32(encoded + 28, ninaos_crc32(encoded, 28));
    CHECK(ab_metadata_decode(encoded, &decoded) != NINAOS_OK);
    CHECK(ninaos_crc32((const uint8_t *)"123456789", 9) ==
          UINT32_C(0xcbf43926));

    CHECK(ab_init(&ab, &layout) == NINAOS_OK);
    CHECK(ab_set_slot(&ab, 0, image_a, sizeof(image_a), 1) == NINAOS_OK);
    CHECK(ab_set_slot(&ab, 1, image_b, sizeof(image_b), 2) == NINAOS_OK);
    CHECK(ab_boot(&ab) == NINAOS_OK && ab.selected == 1);
    CHECK(ab_set_slot(&ab, 1, image_a, sizeof(image_a), 3) ==
          NINAOS_ERR_INVALID);
    CHECK(ab_begin_update(&ab, 0, sizeof(image_new)) == NINAOS_OK);
    CHECK(ab_boot(&ab) == NINAOS_OK && ab.selected == 1);
    CHECK(ab_complete_update(&ab, 0, image_new, sizeof(image_new)) == NINAOS_OK);
    CHECK(ab_boot(&ab) == NINAOS_OK && ab.selected == 0);
    CHECK(ab_mark_boot_failure(&ab) == NINAOS_OK && ab.selected == 1);

    CHECK(ab_init(&corrupt, &layout) == NINAOS_OK);
    CHECK(ab_set_slot(&corrupt, 0, image_a, sizeof(image_a), 1) == NINAOS_OK);
    CHECK(ab_set_slot(&corrupt, 1, image_b, sizeof(image_b), 2) == NINAOS_OK);
    CHECK(ab_boot(&corrupt) == NINAOS_OK && corrupt.selected == 1);
    image_b[0] ^= 0xff;
    CHECK(ab_boot(&corrupt) == NINAOS_OK && corrupt.selected == 0);
    CHECK(corrupt.slots[1].metadata.state == NINAOS_AB_ROLLED_BACK);

    CHECK(ab_init(&interrupted, &layout) == NINAOS_OK);
    CHECK(ab_set_slot(&interrupted, 0, image_a, sizeof(image_a), 1) ==
          NINAOS_OK);
    CHECK(ab_begin_update(&interrupted, 1, sizeof(image_new)) == NINAOS_OK);
    CHECK(ab_boot(&interrupted) == NINAOS_OK && interrupted.selected == 0);
    CHECK(interrupted.slots[1].metadata.state == NINAOS_AB_WRITING);
    {
        NinaOsAb no_update;
        NinaOsAb generation;
        NinaOsAb both;
        CHECK(ab_init(&no_update, &layout) == NINAOS_OK);
        CHECK(ab_complete_update(&no_update, 0, image_a, sizeof(image_a)) ==
              NINAOS_ERR_STATE);
        CHECK(ab_init(&generation, &layout) == NINAOS_OK);
        CHECK(ab_set_slot(&generation, 0, image_a, sizeof(image_a),
                          UINT64_MAX) == NINAOS_OK);
        CHECK(ab_begin_update(&generation, 1, sizeof(image_new)) ==
              NINAOS_ERR_OVERFLOW);
        CHECK(ab_init(&both, &layout) == NINAOS_OK);
        CHECK(ab_set_slot(&both, 0, image_a, sizeof(image_a), 1) == NINAOS_OK);
        CHECK(ab_set_slot(&both, 1, image_new, sizeof(image_new), 2) ==
              NINAOS_OK);
        CHECK(ab_boot(&both) == NINAOS_OK && both.selected == 1);
        CHECK(ab_mark_boot_failure(&both) == NINAOS_OK && both.selected == 0);
        CHECK(ab_mark_boot_failure(&both) == NINAOS_ERR_STATE &&
              both.selected == -1);
    }
    CHECK(ab_init(&empty, &layout) == NINAOS_OK);
    CHECK(ab_boot(&empty) == NINAOS_ERR_STATE);
}

int main(void)
{
    test_common();
    test_board();
    test_scheduler();
    test_time_queue_uart();
    test_nbc_vm();
    test_nbc_loader_negative();
    test_vm_features();
    test_shell();
    test_framebuffer();
    test_syscall();
    test_ab();
    if (failures == 0) {
        puts("NiNa_OS host tests: PASS");
        return 0;
    }
    fprintf(stderr, "NiNa_OS host tests: %u failure(s)\n", failures);
    return 1;
}
