#include "protocol/msp_cli.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void c2_cli_init(c2_cli_t *cli, c2_cli_write_fn write_fn, c2_cli_exec_fn exec_fn) {
    memset(cli, 0, sizeof(*cli));
    cli->write_fn = write_fn;
    cli->exec_fn  = exec_fn;
}

void c2_cli_feed_byte(c2_cli_t *cli, uint8_t ch) {
    if (ch == '\r' || ch == '\n') {
        if (cli->len > 0) {
            cli->line[cli->len] = '\0';
            if (cli->exec_fn) {
                cli->exec_fn(cli->line, cli->write_fn);
            }
            cli->len = 0;
        }
        return;
    }
    if (ch == '\b' || ch == 0x7Fu) {
        if (cli->len > 0) cli->len--;
        return;
    }
    if (ch >= 0x20u && ch < 0x7Fu && cli->len < (C2_CLI_LINE_MAX - 1u)) {
        cli->line[cli->len++] = (char)ch;
    }
}

void c2_cli_printf(c2_cli_write_fn write_fn, const char *fmt, ...) {
    if (!write_fn) return;
    /* Called synchronously by the main loop only. Keep float formatting off the stack. */
    static char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t len = (size_t)n;
        if (len >= sizeof(buf)) return; /* Never send a partial JSON line. */
        write_fn(buf, len);
    }
}
