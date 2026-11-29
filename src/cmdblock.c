#include "cmdblock.h"

#include <string.h>

static uint32_t le_read32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le_read64(const unsigned char *p)
{
    uint64_t lo = le_read32(p);
    uint64_t hi = le_read32(p + 4);
    return lo | (hi << 32);
}

static void le_write32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v);
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void le_write64(unsigned char *p, uint64_t v)
{
    le_write32(p, (uint32_t)v);
    le_write32(p + 4, (uint32_t)(v >> 32));
}

void cmdblock_init(cmdblock_t *b, quark_transport_t *t)
{
    memset(b, 0, sizeof(*b));
    b->t = t;
    b->valid = (t->read(t->ctx, b->in, CMDBLOCK_SIZE) == 0);
}

int32_t cmdblock_validate(cmdblock_t *b)
{
    uint32_t magic = le_read32(b->in + b->in_pos);
    b->in_pos += 4;
    if (magic != CMDBLOCK_INPUT_MAGIC) return CMDBLOCK_INVALID_CMD_ID;
    int32_t id = (int32_t)le_read32(b->in + b->in_pos);
    b->in_pos += 4;
    return id;
}

int32_t cmdblock_read32(cmdblock_t *b)
{
    int32_t v = (int32_t)le_read32(b->in + b->in_pos);
    b->in_pos += 4;
    return v;
}

int64_t cmdblock_read64(cmdblock_t *b)
{
    int64_t v = (int64_t)le_read64(b->in + b->in_pos);
    b->in_pos += 8;
    return v;
}

void cmdblock_read_string(cmdblock_t *b, char *buf, size_t bufsz)
{
    int32_t len = cmdblock_read32(b);
    if (len < 0) len = 0;

    size_t copy = (size_t)len;
    if (bufsz > 0 && copy > bufsz - 1) copy = bufsz - 1;

    if (bufsz > 0) {
        if (copy > 0) memcpy(buf, b->in + b->in_pos, copy);
        buf[copy] = '\0';
    }
    b->in_pos += len;
}

void cmdblock_write32(cmdblock_t *b, int32_t val)
{
    le_write32(b->out + b->out_pos, (uint32_t)val);
    b->out_pos += 4;
}

void cmdblock_write64(cmdblock_t *b, int64_t val)
{
    le_write64(b->out + b->out_pos, (uint64_t)val);
    b->out_pos += 8;
}

void cmdblock_write_string(cmdblock_t *b, const char *val)
{
    size_t len = strlen(val);
    cmdblock_write32(b, (int32_t)len);
    if (b->out_pos + (int)len <= CMDBLOCK_SIZE) {
        memcpy(b->out + b->out_pos, val, len);
        b->out_pos += (int)len;
    }
}

int cmdblock_send_buffer(cmdblock_t *b, const void *buf, int len)
{
    return b->t->write(b->t->ctx, buf, len);
}

int cmdblock_get_buffer(cmdblock_t *b, void *buf, int len)
{
    return b->t->read(b->t->ctx, buf, len);
}

void cmdblock_response_start(cmdblock_t *b)
{
    b->out_pos = 0;
    le_write32(b->out + 0, CMDBLOCK_OUTPUT_MAGIC);
    le_write32(b->out + 4, CMDBLOCK_RESULT_SUCCESS);
    b->out_pos = 8;
}

void cmdblock_response_end(cmdblock_t *b)
{
    b->t->write(b->t->ctx, b->out, CMDBLOCK_SIZE);
}

void cmdblock_respond_failure(cmdblock_t *b, int32_t rc)
{
    b->out_pos = 0;
    le_write32(b->out + 0, CMDBLOCK_OUTPUT_MAGIC);
    le_write32(b->out + 4, (uint32_t)rc);
    b->out_pos = 8;
    cmdblock_response_end(b);
}

void cmdblock_respond_empty(cmdblock_t *b)
{
    cmdblock_response_start(b);
    cmdblock_response_end(b);
}
