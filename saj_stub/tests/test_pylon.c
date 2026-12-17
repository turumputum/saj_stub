#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pylon.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static can_packet_t tx[MAX_REPLIES];
static const uint8_t expected[14][8] = {
    {0xd4,0x0a,0x30,0x75,0xe2,0x04,60,100},
    {0x7c,0x0b,0xd8,0x09,0x30,0x75,0x30,0x75},
    {0xe4,0x0c,0xe4,0x0c,1,0,1,0},
    {0xe2,0x04,0xe2,0x04,1,0,1,0},
    {3},
    {0x78,0xb4,0x78,0xb4,1,0,1,0},
    {0xe2,0x04,0xe2,0x04,1,0,1,0},
    {0xaa,0xaa,0xff,60},
    {0},
    {0xe2,0x04,0xe2,0x04},
    {0xd4,0x0a,0,0,0,0,60,100},
    {0xe2,0x04,0,0,0x7c,0x0b,0xd8,0x09},
    {0},
    {0x0c,0x12,0x0c,0x12,1,0,1,0}
};
static const uint8_t setup[4][8] = {
    {1,0,2,1,1,2}, {84,0,6,14,13,1,100,0}, {'P','Y','L','O','N','T','E','C'}, {'H'}
};

static void check_query(bool ext, uint8_t addr, bool extra, uint8_t query)
{
    can_packet_t req = {.id = ext ? 0x4200u : 0x420u, .ext = ext, .dlc = 8};
    req.data[0] = query;
    memset(tx, 0x55, sizeof(tx));
    unsigned count = pylon_reply(&req, addr, extra, 255, tx);
    CHECK(count == (query == 2 ? 4u : (extra ? 14u : 9u)));
    for (unsigned i = 0; i < count; ++i) {
        unsigned id = (query == 2 ? 0x731u : 0x421u) + i;
        CHECK(tx[i].ext == ext && !tx[i].rtr && tx[i].dlc == 8);
        CHECK(tx[i].id == (ext ? 16*id + addr : id));
        CHECK(memcmp(tx[i].data, query == 2 ? setup[i] : expected[i], 8) == 0);
    }
    if (!query) {
        CHECK(pylon_reply(&req, addr, extra, 0, tx) == count);
        CHECK(tx[7].data[2] == 0 && tx[7].data[0] == 0xaa && tx[7].data[1] == 0xaa);
    }
}

int main(void)
{
    for (unsigned a = 0; a <= 15; ++a) {
        for (int i = 0; i < 8; ++i)
            check_query((i&1)!=0, (uint8_t)a, (i&2)!=0, (i&4) ? 2 : 0);
    }
    can_packet_t r = {.id = 0x4200, .ext = true, .dlc = 8};
    CHECK(!pylon_reply(&r, 16, false, 0, tx));
    r.rtr = true;
    CHECK(!pylon_reply(&r, 0, false, 0, tx));
    r.rtr = false;
    for (int i = 0; i < 16; ++i) {
        r.dlc = (uint8_t)i;
        if (i != 8) CHECK(!pylon_reply(&r, 0, false, 0, tx));
    }
    r.dlc = 8;
    for (int i = 0; i < 256; ++i) {
        r.data[0] = (uint8_t)i;
        if (i != 0 && i != 2) CHECK(!pylon_reply(&r, 0, false, 0, tx));
    }
    r.data[0] = 0;
    r.ext = false;
    CHECK(!pylon_reply(&r, 0, false, 0, tx));
    r.ext = true;
    const unsigned ignore[] = {0x420,0x4201,0x4210,0x1094,0xf4,0xf5,0x351,0x1fffffff};
    for (unsigned i = 0; i < sizeof(ignore)/sizeof(*ignore); ++i) {
        r.id = ignore[i];
        CHECK(!pylon_reply(&r, 0, false, 0, tx));
    }
    puts("PASS: 128 reply variants, exact payloads, current limits, heartbeat and invalid requests");
    return 0;
}
