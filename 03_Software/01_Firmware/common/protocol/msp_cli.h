#ifndef C2_MSP_CLI_H
#define C2_MSP_CLI_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Lightweight line-based CLI & WebSerial telemetry parser.
 * Supports human-readable commands and compact JSON telemetry lines (`$T,{...}\n`)
 * so 02_Host_App/c2_studio.html can plot live 3D attitude, BMI270 gyro/accel,
 * tune PIDs, run prop-off motor tests, and inspect faults over WebSerial @ 115200.
 */

#define C2_CLI_LINE_MAX  96u

typedef void (*c2_cli_write_fn)(const char *str, size_t len);
typedef void (*c2_cli_exec_fn)(const char *line, c2_cli_write_fn write_fn);

typedef struct {
    char            line[C2_CLI_LINE_MAX];
    uint8_t         len;
    c2_cli_write_fn write_fn;
    c2_cli_exec_fn  exec_fn;
} c2_cli_t;

void c2_cli_init(c2_cli_t *cli, c2_cli_write_fn write_fn, c2_cli_exec_fn exec_fn);
void c2_cli_feed_byte(c2_cli_t *cli, uint8_t ch);
void c2_cli_printf(c2_cli_write_fn write_fn, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* C2_MSP_CLI_H */
