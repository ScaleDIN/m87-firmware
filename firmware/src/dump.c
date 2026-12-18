/* dump.c - read-only flash readout; see dump.h for the protocol. */
#include "dump.h"

#include <string.h>

static const dump_hal_t *g;

uint32_t dump_crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void report(uint8_t cmd, uint8_t n, const uint8_t *payload, uint8_t rep[64])
{
    memset(rep, 0xFF, 64);
    rep[0] = 0x05; rep[1] = cmd; rep[2] = n; rep[3] = 0;
    memcpy(rep + 4, payload, n);
}

static void send_end(uint8_t cmd, uint8_t status, uint32_t len, uint32_t crc)
{
    uint8_t p[9], rep[64];
    p[0] = status;
    put32(p + 1, len);
    put32(p + 5, crc);
    report((uint8_t)(cmd | 0x80u), 9, p, rep);
    (void)g->send_wait(rep);
}

static void do_info(void)
{
    uint8_t p[14], rep[64], jedec[3] = {0, 0, 0}, rems[2] = {0, 0};
    if (g->external_size() && g->external_ids) {
        g->external_ids(jedec, rems);
    }
    p[0] = DUMP_PROTO_VERSION;
    put32(p + 1, g->internal_mid);
    put32(p + 5, g->internal_size);
    memcpy(p + 9, jedec, 3);
    memcpy(p + 12, rems, 2);
    report(DUMP_CMD_INFO, sizeof p, p, rep);
    (void)g->send_wait(rep);
}

static void do_read(uint8_t cmd, uint32_t addr, uint32_t len)
{
    int ext = (cmd == DUMP_CMD_READ_EXT);
    uint32_t size = ext ? g->external_size() : g->internal_size;
    uint8_t buf[4 + DUMP_CHUNK], rep[64];
    uint32_t crc = 0, done = 0;

    if (ext && size == 0) {
        send_end(cmd, DUMP_ERR_NO_EXT, 0, 0);
        return;
    }
    if (len == 0 || len > DUMP_MAX_LEN || addr >= size || len > size - addr) {
        send_end(cmd, DUMP_ERR_RANGE, 0, 0);
        return;
    }
    while (done < len) {
        uint32_t n = len - done < DUMP_CHUNK ? len - done : DUMP_CHUNK;
        put32(buf, addr + done);
        if (ext) {
            if (g->read_external(addr + done, buf + 4, n)) {
                send_end(cmd, DUMP_ERR_NO_EXT, done, crc);
                return;
            }
        } else {
            g->read_internal(addr + done, buf + 4, n);
        }
        crc = dump_crc32_update(crc, buf + 4, n);
        report(cmd, (uint8_t)(4u + n), buf, rep); /* payload = addr u32 + data ... */
        rep[2] = (uint8_t)n;                       /* ... but the length byte counts data only */
        if (g->send_wait(rep)) {
            return;                              /* host went away: nothing more we can say */
        }
        done += n;
        if (g->kick) {
            g->kick();
        }
    }
    send_end(cmd, DUMP_OK, len, crc);
}

void dump_init(const dump_hal_t *hal)
{
    g = hal;
}

int dump_handle_report(const uint8_t *rep, uint32_t len)
{
    if (!g || len < 4u || rep[0] != 0x05) {
        return 0;
    }
    switch (rep[1]) {
    case DUMP_CMD_INFO:
        do_info();
        return 1;
    case DUMP_CMD_READ_INT:
    case DUMP_CMD_READ_EXT:
        if (len < 12u || rep[2] != 8) {
            send_end(rep[1], DUMP_ERR_RANGE, 0, 0);
            return 1;
        }
        do_read(rep[1], get32(rep + 4), get32(rep + 8));
        return 1;
    default:
        return 0;                                /* not ours: OTA handles it */
    }
}
