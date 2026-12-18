/* ota_core.c - see ota_core.h for the protocol and the safety rules. */
#include "ota_core.h"

#include <string.h>

#define CMD_ID   0x01u
#define CMD_OTA  0x02u
#define SUB_START 0x01u
#define SUB_END   0x02u
#define BLOCK     16u
#define BLOCK_REC 20u           /* idx u16 + 16 data + crc16 */

static const ota_hal_t *g_hal;
static int g_selftest_failed;

static struct {
    int      active;
    uint32_t running;          /* base of the bank we run from */
    uint32_t target;           /* base of the bank we write */
    uint32_t next_idx;         /* next expected 16-byte block index */
    uint32_t erased_upto;      /* bytes [0, erased_upto) of target are erased */
    int      have_flag_byte;
    uint8_t  flag_byte;        /* original byte at OTA_FLAG_OFF (written as 0xFF until commit) */
} s;

/* ------------------------------------------------------------------ helpers */

uint16_t ota_crc16_modbus(const uint8_t *p, uint32_t n)
{
    uint16_t crc = 0xFFFFu;
    while (n--) {
        uint8_t b = *p++;
        for (int i = 0; i < 8; i++) {
            crc = (uint16_t)((crc >> 1) ^ (((crc ^ b) & 1u) ? 0xA001u : 0u));
            b >>= 1;
        }
    }
    return crc;
}

/* Telink image CRC = reflected CRC-32 (poly 0xEDB88320), init 0xFFFFFFFF, NO final xor */
uint32_t ota_telink_crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return crc;
}

static uint32_t rd32(uint32_t addr)
{
    uint8_t b[4];
    g_hal->read(addr, b, 4);
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static void send(uint8_t cmd, uint8_t len, const uint8_t *payload)
{
    uint8_t rep[OTA_REPORT_LEN];
    memset(rep, 0xFF, sizeof rep);
    rep[0] = OTA_REPORT_ID;
    rep[1] = cmd;
    rep[2] = len;
    rep[3] = 0;
    if (len) {
        memcpy(&rep[4], payload, len);
    }
    g_hal->send_report(rep);
}

static void send_result(uint8_t status)
{
    const uint8_t p[3] = {0x06, 0xFF, status};   /* -> [5,2,3,0,6,0xFF,status] */
    send(CMD_OTA, 3, p);
}

static void send_ack(void)
{
    const uint8_t p[1] = {0x00};                  /* [5,2,1,0,0]: anything but a result report */
    send(CMD_OTA, 1, p);
}

static void fail(uint8_t status)
{
    s.active = 0;                                 /* target bank stays unflagged = never bootable */
    send_result(status);
}

/* Is [addr, addr+len) entirely inside the inactive bank? This is the only region we erase/program
 * (plus the single old-flag byte at commit). Checked here AND by the platform layer. */
static int in_target(uint32_t addr, uint32_t len)
{
    return s.target != s.running
        && addr >= s.target && len <= OTA_BANK_SIZE && addr - s.target <= OTA_BANK_SIZE - len;
}

static int guarded_erase(uint32_t addr)
{
    if (!in_target(addr, OTA_SECTOR_SIZE) || (addr & (OTA_SECTOR_SIZE - 1u))) {
        return OTA_ERR_GUARD;
    }
    if (g_hal->erase_sector(addr)) {
        return OTA_ERR_ERASE;
    }
    uint8_t buf[64];
    for (uint32_t off = 0; off < OTA_SECTOR_SIZE; off += sizeof buf) {   /* verify blank */
        g_hal->read(addr + off, buf, sizeof buf);
        for (uint32_t i = 0; i < sizeof buf; i++) {
            if (buf[i] != 0xFF) {
                return OTA_ERR_ERASE;
            }
        }
    }
    return OTA_OK;
}

static int verified_program(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint8_t back[BLOCK];
    if (len > BLOCK) {
        return OTA_ERR_GUARD;
    }
    if (g_hal->program(addr, data, len)) {
        return OTA_ERR_PROGRAM;
    }
    g_hal->read(addr, back, len);
    return memcmp(back, data, len) ? OTA_ERR_PROGRAM : OTA_OK;
}

static int determine_banks(void)
{
    uint32_t run = g_hal->running_base();
    uint8_t magic[4];
    if (run != 0 && run != OTA_BANK_SIZE) {
        return OTA_ERR_BANK;
    }
    g_hal->read(run + OTA_FLAG_OFF, magic, 4);         /* we must really be running from there */
    if (memcmp(magic, "KNLT", 4) != 0) {
        return OTA_ERR_BANK;
    }
    s.running = run;
    s.target = run ^ OTA_BANK_SIZE;
    return OTA_OK;
}

/* ------------------------------------------------------------------ public */

void ota_init(const ota_hal_t *hal)
{
    g_hal = hal;
    memset(&s, 0, sizeof s);
    g_selftest_failed = 0;
}

int ota_selftest(void)
{
    static const uint8_t pat[BLOCK] = {'M', '8', '7', '-', 'O', 'T', 'A', '-', 'T', 'E', 'S', 'T', 0x5A, 0xA5, 0x00, 0xFF};
    int rc = determine_banks();
    if (rc == OTA_OK && g_hal->unlock) {
        g_hal->unlock();
    }
    if (rc == OTA_OK) {
        rc = guarded_erase(s.target + OTA_SELFTEST_OFF);
    }
    if (rc == OTA_OK) {
        rc = in_target(s.target + OTA_SELFTEST_OFF, BLOCK) ? verified_program(s.target + OTA_SELFTEST_OFF, pat, BLOCK)
                                                           : OTA_ERR_GUARD;
    }
    if (rc == OTA_OK) {
        rc = guarded_erase(s.target + OTA_SELFTEST_OFF);  /* leave it blank */
    }
    g_selftest_failed = (rc != OTA_OK);
    return rc;
}

uint32_t ota_running_crc(void)
{
    uint32_t run = g_hal->running_base();
    uint32_t size = rd32(run + 0x18u);
    if (size < 8u || size > OTA_BANK_SIZE) {
        return 0;
    }
    return rd32(run + size - 4u);
}

static void handle_start(void)
{
    int rc = determine_banks();
    if (rc != OTA_OK) {
        fail((uint8_t)rc);
        return;
    }
    if (g_hal->unlock) {
        g_hal->unlock();
    }
    s.active = 1;
    s.next_idx = 0;
    s.erased_upto = 0;
    s.have_flag_byte = 0;
    send_ack();
}

static int write_block(uint32_t idx, const uint8_t data[BLOCK])
{
    uint32_t off = idx * BLOCK;
    uint8_t buf[BLOCK];
    int rc;

    if (idx != s.next_idx) {
        return OTA_ERR_SEQUENCE;
    }
    if (off + BLOCK > OTA_MAX_IMAGE) {
        return OTA_ERR_RANGE;
    }
    while (s.erased_upto < off + BLOCK) {                  /* erase sectors just ahead of use */
        rc = guarded_erase(s.target + s.erased_upto);
        if (rc != OTA_OK) {
            return rc;
        }
        s.erased_upto += OTA_SECTOR_SIZE;
    }
    memcpy(buf, data, BLOCK);
    if (off <= OTA_FLAG_OFF && OTA_FLAG_OFF < off + BLOCK) { /* keep the boot flag blank until commit */
        s.flag_byte = buf[OTA_FLAG_OFF - off];
        s.have_flag_byte = 1;
        buf[OTA_FLAG_OFF - off] = 0xFF;
    }
    if (!in_target(s.target + off, BLOCK)) {
        return OTA_ERR_GUARD;
    }
    rc = verified_program(s.target + off, buf, BLOCK);
    if (rc == OTA_OK) {
        s.next_idx++;
    }
    return rc;
}

static void handle_data(const uint8_t *body, uint32_t len)
{
    if (!s.active) {
        fail(OTA_ERR_NOT_STARTED);
        return;
    }
    for (uint32_t r = 0; r < len; r += BLOCK_REC) {
        const uint8_t *rec = body + r;
        uint16_t crc = (uint16_t)(rec[18] | (rec[19] << 8));
        if (ota_crc16_modbus(rec, 18) != crc) {
            fail(OTA_ERR_BLOCK_CRC);
            return;
        }
        int rc = write_block((uint32_t)(rec[0] | (rec[1] << 8)), rec + 2);
        if (rc != OTA_OK) {
            fail((uint8_t)rc);
            return;
        }
    }
    send_ack();
}

static void handle_end(const uint8_t *p)
{
    uint16_t last = (uint16_t)(p[2] | (p[3] << 8));
    uint16_t neg = (uint16_t)(p[4] | (p[5] << 8));
    uint8_t chunk[64];
    uint8_t one;

    if (!s.active) {
        fail(OTA_ERR_NOT_STARTED);
        return;
    }
    if ((uint16_t)(last + neg) != 0 || (uint32_t)last + 1u != s.next_idx) {
        fail(OTA_ERR_END_INDEX);
        return;
    }
    /* image sanity: header size, magic, size within what we received */
    uint32_t size = rd32(s.target + 0x18u);
    uint8_t magic_rest[3];
    g_hal->read(s.target + OTA_FLAG_OFF + 1u, magic_rest, 3);
    if (!s.have_flag_byte || s.flag_byte != 'K' || memcmp(magic_rest, "NLT", 3) != 0
        || size < OTA_FLAG_OFF + 8u || size > s.next_idx * BLOCK || size > OTA_MAX_IMAGE) {
        fail(OTA_ERR_IMAGE);
        return;
    }
    /* whole-image CRC, computed over the image as it will boot (flag byte restored to 'K') */
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t off = 0; off < size - 4u; off += sizeof chunk) {
        uint32_t n = (size - 4u - off < sizeof chunk) ? size - 4u - off : sizeof chunk;
        g_hal->read(s.target + off, chunk, n);
        if (off <= OTA_FLAG_OFF && OTA_FLAG_OFF < off + n) {
            chunk[OTA_FLAG_OFF - off] = s.flag_byte;
        }
        crc = ota_telink_crc32_update(crc, chunk, n);
    }
    if (crc != rd32(s.target + size - 4u)) {
        fail(OTA_ERR_IMAGE_CRC);
        return;
    }
    /* commit: flag the new bank, then clear the old bank's flag byte (the one write outside target) */
    if (!in_target(s.target + OTA_FLAG_OFF, 1) || verified_program(s.target + OTA_FLAG_OFF, &s.flag_byte, 1) != OTA_OK) {
        fail(OTA_ERR_COMMIT);
        return;
    }
    one = 0x00;
    if (g_hal->program(s.running + OTA_FLAG_OFF, &one, 1)) {
        /* new bank is flagged and complete; old flag still set. Report failure, don't reboot. */
        fail(OTA_ERR_COMMIT);
        return;
    }
    s.active = 0;
    send_result(OTA_OK);
    g_hal->request_reboot(200);
}

void ota_handle_report(const uint8_t *rep, uint32_t len)
{
    if (len < 4u || rep[0] != OTA_REPORT_ID) {
        return;
    }
    uint8_t cmd = rep[1], n = rep[2];
    const uint8_t *body = rep + 4;
    if (4u + n > len) {
        return;                                   /* malformed: ignore */
    }
    if (cmd == CMD_ID) {
        uint32_t ver = rd32(g_hal->running_base() + 2u) & 0x7FFFFFFFu;
        uint32_t crc = ota_running_crc();
        uint8_t p[8];
        if (g_selftest_failed) {
            ver |= OTA_VER_FLAG_SELFTEST_FAILED;
        }
        for (int i = 0; i < 4; i++) {
            p[i] = (uint8_t)(ver >> (8 * i));
            p[4 + i] = (uint8_t)(crc >> (8 * i));
        }
        send(CMD_ID, 8, p);
    } else if (cmd == CMD_OTA) {
        if (n == 2 && body[0] == SUB_START) {
            handle_start();
        } else if (n == 6 && body[0] == SUB_END) {
            handle_end(body);
        } else if (n && n % BLOCK_REC == 0 && n <= 3u * BLOCK_REC) {
            handle_data(body, n);
        } else {
            fail(OTA_ERR_SEQUENCE);
        }
    }
}
