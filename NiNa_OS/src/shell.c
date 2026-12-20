#include "ninaos/shell.h"

static NinaOsStatus write_bytes(NinaOsShell *shell, const char *data,
                                size_t length)
{
    if (shell == NULL || shell->hal == NULL || shell->hal->uart_write == NULL ||
        (length != 0 && data == NULL)) {
        return NINAOS_ERR_INVALID;
    }
    return shell->hal->uart_write(shell->hal->ctx, (const uint8_t *)data,
                                  length);
}

static NinaOsStatus write_literal(NinaOsShell *shell, const char *text)
{
    size_t length = 0;
    if (text == NULL) {
        return NINAOS_ERR_INVALID;
    }
    while (text[length] != '\0') {
        length++;
    }
    return write_bytes(shell, text, length);
}

static NinaOsStatus write_u64(NinaOsShell *shell, uint64_t value)
{
    char reverse[20];
    char output[20];
    size_t count = 0;
    size_t i;
    do {
        reverse[count++] =
            (char)('0' + (unsigned int)(value % 10u));
        value /= 10u;
    } while (value != 0);
    for (i = 0; i < count; i++) {
        output[i] = reverse[count - i - 1];
    }
    return write_bytes(shell, output, count);
}

static NinaOsStatus write_u32(NinaOsShell *shell, uint32_t value)
{
    return write_u64(shell, (uint64_t)value);
}

static const char *task_state_name(NinaOsTaskState state)
{
    switch (state) {
    case NINAOS_TASK_READY: return "ready";
    case NINAOS_TASK_RUNNING: return "running";
    case NINAOS_TASK_SLEEPING: return "sleeping";
    case NINAOS_TASK_BLOCKED: return "blocked";
    case NINAOS_TASK_TERMINATED: return "terminated";
    default: return NULL;
    }
}

static NinaOsStatus write_snapshot(NinaOsShell *shell,
                                   const NinaOsTaskSnapshot *snapshot)
{
    const char *state;
    NinaOsStatus status;
    if (snapshot == NULL) {
        return NINAOS_ERR_INVALID;
    }
    state = task_state_name(snapshot->state);
    if (state == NULL) {
        return NINAOS_ERR_STATE;
    }
    status = write_u32(shell, snapshot->id);
    if (status == NINAOS_OK) status = write_literal(shell, " ");
    if (status == NINAOS_OK) status = write_literal(shell, state);
    if (status == NINAOS_OK) status = write_literal(shell, " ");
    if (status == NINAOS_OK) status = write_u32(shell, snapshot->run_count);
    if (status == NINAOS_OK) status = write_literal(shell, " ");
    if (status == NINAOS_OK) status = write_u64(shell, snapshot->wake_tick);
    if (status == NINAOS_OK) status = write_literal(shell, " ");
    if (status == NINAOS_OK) status = write_u32(shell, snapshot->slot);
    if (status == NINAOS_OK) status = write_literal(shell, " ");
    if (status == NINAOS_OK) {
        status = write_u32(shell,
                           (uint32_t)(snapshot->current ? 1u : 0u));
    }
    if (status == NINAOS_OK) status = write_literal(shell, "\n");
    return status;
}

static bool next_token(const char *line, size_t length, size_t *cursor,
                       const char **start, size_t *token_length)
{
    size_t begin;
    if (line == NULL || cursor == NULL || start == NULL ||
        token_length == NULL) {
        return false;
    }
    while (*cursor < length &&
           (line[*cursor] == ' ' || line[*cursor] == '\t')) {
        (*cursor)++;
    }
    if (*cursor == length) {
        return false;
    }
    begin = *cursor;
    while (*cursor < length && line[*cursor] != ' ' &&
           line[*cursor] != '\t') {
        (*cursor)++;
    }
    *start = line + begin;
    *token_length = *cursor - begin;
    return true;
}

static bool token_is(const char *token, size_t length, const char *expected)
{
    size_t i = 0;
    if (expected == NULL) {
        return false;
    }
    while (expected[i] != '\0') {
        if (i >= length || token[i] != expected[i]) {
            return false;
        }
        i++;
    }
    return i == length;
}

static bool parse_u32(const char *text, size_t length, uint32_t *out)
{
    size_t i = 0;
    uint32_t base = 10;
    uint32_t value = 0;
    if (text == NULL || out == NULL || length == 0) {
        return false;
    }
    if (length > 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        i = 2;
        if (i == length) {
            return false;
        }
    }
    for (; i < length; i++) {
        uint32_t digit;
        char c = text[i];
        if (c >= '0' && c <= '9') {
            digit = (uint32_t)(c - '0');
        } else if (base == 16 && c >= 'a' && c <= 'f') {
            digit = (uint32_t)(c - 'a') + 10u;
        } else if (base == 16 && c >= 'A' && c <= 'F') {
            digit = (uint32_t)(c - 'A') + 10u;
        } else {
            return false;
        }
        if (digit >= base || value > (UINT32_MAX - digit) / base) {
            return false;
        }
        value = value * base + digit;
    }
    *out = value;
    return true;
}

NinaOsStatus shell_init(NinaOsShell *shell, NinaOsScheduler *scheduler,
                        const NinaOsHal *hal, bool privileged)
{
    if (shell == NULL || scheduler == NULL || hal == NULL ||
        hal->uart_write == NULL) {
        return NINAOS_ERR_INVALID;
    }
    *shell = (NinaOsShell){0};
    shell->scheduler = scheduler;
    shell->hal = hal;
    shell->privileged = privileged;
    return NINAOS_OK;
}

NinaOsStatus shell_execute(NinaOsShell *shell, const char *line, size_t length)
{
    const char *command;
    size_t command_length;
    size_t cursor = 0;

    if (shell == NULL || (length != 0 && line == NULL)) {
        return NINAOS_ERR_INVALID;
    }
    if (!next_token(line, length, &cursor, &command, &command_length)) {
        return NINAOS_OK;
    }

    if (token_is(command, command_length, "help")) {
        const char *extra;
        size_t extra_length;
        if (next_token(line, length, &cursor, &extra, &extra_length)) {
            return NINAOS_ERR_INVALID;
        }
        return write_literal(shell, "help ps peek poke reboot mount\n");
    }
    if (token_is(command, command_length, "ps")) {
        NinaOsTaskSnapshot snapshots[NINAOS_MAX_TASKS];
        size_t count = 0;
        size_t i;
        NinaOsStatus status;
        const char *extra;
        size_t extra_length;
        if (next_token(line, length, &cursor, &extra, &extra_length)) {
            return NINAOS_ERR_INVALID;
        }
        status = scheduler_snapshot(shell->scheduler, snapshots,
                                    NINAOS_MAX_TASKS, &count);
        if (status != NINAOS_OK) {
            return status;
        }
        status = write_literal(shell, "ps ");
        if (status == NINAOS_OK) {
            status = write_u32(shell, (uint32_t)count);
        }
        if (status == NINAOS_OK) {
            status = write_literal(shell, "\n");
        }
        for (i = 0; i < count && status == NINAOS_OK; i++) {
            status = write_snapshot(shell, &snapshots[i]);
        }
        return status;
    }
    if (token_is(command, command_length, "peek")) {
        const char *address_text;
        size_t address_length;
        const char *extra;
        size_t extra_length;
        uint32_t address;
        if (!next_token(line, length, &cursor, &address_text, &address_length) ||
            next_token(line, length, &cursor, &extra, &extra_length) ||
            !parse_u32(address_text, address_length, &address)) {
            return NINAOS_ERR_INVALID;
        }
        if (!shell->privileged) {
            return NINAOS_ERR_PERMISSION;
        }
        if (address >= NINAOS_SHELL_MEMORY_SIZE) {
            return NINAOS_ERR_LIMIT;
        }
        {
            NinaOsStatus status = write_literal(shell, "peek ");
            if (status == NINAOS_OK) {
                status = write_u32(shell, shell->memory[address]);
            }
            if (status == NINAOS_OK) {
                status = write_literal(shell, "\n");
            }
            return status;
        }
    }
    if (token_is(command, command_length, "poke")) {
        const char *address_text;
        size_t address_length;
        const char *value_text;
        size_t value_length;
        const char *extra;
        size_t extra_length;
        uint32_t address;
        uint32_t value;
        if (!next_token(line, length, &cursor, &address_text, &address_length) ||
            !next_token(line, length, &cursor, &value_text, &value_length) ||
            next_token(line, length, &cursor, &extra, &extra_length) ||
            !parse_u32(address_text, address_length, &address) ||
            !parse_u32(value_text, value_length, &value)) {
            return NINAOS_ERR_INVALID;
        }
        if (!shell->privileged) {
            return NINAOS_ERR_PERMISSION;
        }
        if (address >= NINAOS_SHELL_MEMORY_SIZE || value > 255u) {
            return NINAOS_ERR_LIMIT;
        }
        shell->memory[address] = (uint8_t)value;
        return write_literal(shell, "ok\n");
    }
    if (token_is(command, command_length, "reboot")) {
        const char *extra;
        size_t extra_length;
        NinaOsStatus status;
        if (next_token(line, length, &cursor, &extra, &extra_length)) {
            return NINAOS_ERR_INVALID;
        }
        if (!shell->privileged) {
            return NINAOS_ERR_PERMISSION;
        }
        if (shell->hal->reset == NULL) {
            return NINAOS_ERR_UNSUPPORTED;
        }
        status = shell->hal->reset(shell->hal->ctx);
        if (status == NINAOS_OK) {
            status = write_literal(shell, "reboot\n");
        }
        return status;
    }
    if (token_is(command, command_length, "mount")) {
        const char *extra;
        size_t extra_length;
        NinaOsStatus status;
        if (next_token(line, length, &cursor, &extra, &extra_length)) {
            return NINAOS_ERR_INVALID;
        }
        status = write_literal(shell, "mount: unsupported\n");
        return status == NINAOS_OK ? NINAOS_ERR_UNSUPPORTED : status;
    }
    {
        NinaOsStatus status = write_literal(shell, "error: unknown command\n");
        return status == NINAOS_OK ? NINAOS_ERR_INVALID : status;
    }
}

NinaOsStatus shell_feed_byte(NinaOsShell *shell, uint8_t byte)
{
    if (shell == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (byte == '\r') {
        return NINAOS_OK;
    }
    if (byte == '\n') {
        size_t length;
        NinaOsStatus status;
        if (shell->line_overflow) {
            shell->line_length = 0;
            shell->line_overflow = false;
            return NINAOS_ERR_LIMIT;
        }
        length = shell->line_length;
        shell->line_length = 0;
        status = shell_execute(shell, shell->line, length);
        return status;
    }
    if (shell->line_overflow) {
        return NINAOS_OK;
    }
    if (shell->line_length >= NINAOS_SHELL_LINE_SIZE - 1) {
        shell->line_overflow = true;
        return NINAOS_OK;
    }
    shell->line[shell->line_length++] = (char)byte;
    return NINAOS_OK;
}
