#include "pylon.h"
#include <string.h>

// Fictional 84S test fixture, never a set of BMS protection settings.
enum {
    MODULES = 6, CELLS_PER_MODULE = 14, CELLS = MODULES * CELLS_PER_MODULE,
    CELL_MV = 3300, MODULE_MV = CELLS_PER_MODULE * CELL_MV,
    VOLT_DV = CELLS * CELL_MV / 100, NOMINAL_V = (CELLS * 32 + 5) / 10,
    UPPER_DV = CELLS * 35, LOWER_DV = CELLS * 30,
    CAPACITY_AH = 100, SOC = 60, SOH = 100, TEMP = 1250,
    ZERO_A = 30000 // legacy 0.1 A/bit with -3000 A offset
};
_Static_assert(CELLS == 84 && MODULE_MV <= UINT16_MAX, "Check simulated geometry");

static void le16(uint8_t *dst, uint16_t n)
{
    dst[0] = (uint8_t)n;
    dst[1] = (uint8_t)(n >> 8);
}

static void words(can_packet_t *p, uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
    le16(p->data, a);
    le16(p->data + 2, b);
    le16(p->data + 4, c);
    le16(p->data + 6, d);
}

unsigned pylon_reply(const can_packet_t *req, uint8_t addr, bool extra, uint8_t seconds,
                     can_packet_t out[MAX_REPLIES])
{
    if (addr > 15 || req->rtr || req->dlc != 8 ||
        req->id != (req->ext ? 0x4200u : 0x420u)) return 0;
    const uint8_t query = req->data[0];
    if (query != 0 && query != 2) return 0;

    const unsigned count = query == 2 ? 4 : (extra ? MAX_REPLIES : 9);
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t sid = (query == 2 ? 0x731u : 0x421u) + i;
        out[i] = (can_packet_t){.id = req->ext ? (sid << 4) | addr : sid,
                                .ext = req->ext, .dlc = 8};
    }
    if (query == 2) {
        const uint8_t version[8] = {1, 0, 2, 1, 1, 2, 0, 0};
        memcpy(out[0].data, version, 8);
        words(&out[1], CELLS, MODULES | (CELLS_PER_MODULE << 8), NOMINAL_V, CAPACITY_AH);
        memcpy(out[2].data, "PYLONTEC", 8);
        out[3].data[0] = 'H';
        return count;
    }

    words(&out[0], VOLT_DV, ZERO_A, TEMP, SOC | (SOH << 8));
    words(&out[1], UPPER_DV, LOWER_DV, ZERO_A, ZERO_A);
    words(&out[2], CELL_MV, CELL_MV, 1, 1);
    words(&out[3], TEMP, TEMP, 1, 1);
    out[4].data[0] = 3; // Idle. No forced charge or balance requests.
    words(&out[5], MODULE_MV, MODULE_MV, 1, 1);
    words(&out[6], TEMP, TEMP, 1, 1);
    out[7].data[0] = 0xAA; // Charge forbidden
    out[7].data[1] = 0xAA; // Discharge forbidden
    out[7].data[2] = seconds;
    out[7].data[3] = SOC;
    // 429: no extended alarms. Never report a closed relay.
    if (extra) {
        words(&out[9], TEMP, TEMP, 0, 0);
        words(&out[10], VOLT_DV, 0, 0, SOC | (SOH << 8));
        words(&out[11], TEMP, 0, UPPER_DV, LOWER_DV);
        // 42D: signed 32-bit current limits, both zero, no offset.
        words(&out[13], MODULE_MV / 10, MODULE_MV / 10, 1, 1);
    }
    return count;
}
