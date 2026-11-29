#ifndef CMDBLOCK_H
#define CMDBLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

#define CMDBLOCK_SIZE           0x1000
#define CMDBLOCK_INPUT_MAGIC    0x49434C47u
#define CMDBLOCK_OUTPUT_MAGIC   0x4F434C47u
#define CMDBLOCK_RESULT_SUCCESS 0
#define CMDBLOCK_INVALID_CMD_ID 0

typedef struct {
    quark_transport_t *t;

    unsigned char in[CMDBLOCK_SIZE];
    int           in_pos;
    bool          valid;

    unsigned char out[CMDBLOCK_SIZE];
    int           out_pos;
} cmdblock_t;

void cmdblock_init(cmdblock_t *b, quark_transport_t *t);

int32_t cmdblock_validate(cmdblock_t *b);

int32_t cmdblock_read32(cmdblock_t *b);
int64_t cmdblock_read64(cmdblock_t *b);

void cmdblock_read_string(cmdblock_t *b, char *buf, size_t bufsz);

void cmdblock_write32(cmdblock_t *b, int32_t val);
void cmdblock_write64(cmdblock_t *b, int64_t val);
void cmdblock_write_string(cmdblock_t *b, const char *val);

int cmdblock_send_buffer(cmdblock_t *b, const void *buf, int len);
int cmdblock_get_buffer(cmdblock_t *b, void *buf, int len);

void cmdblock_response_start(cmdblock_t *b);

void cmdblock_response_end(cmdblock_t *b);

void cmdblock_respond_failure(cmdblock_t *b, int32_t rc);

void cmdblock_respond_empty(cmdblock_t *b);

#endif
