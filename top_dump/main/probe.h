#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { RECORD_SECONDS = 180, GRP_LAST = 0x54 };
typedef struct {
    uint32_t us, id;
    uint8_t kind, ext, rtr, dlc;
    uint8_t data[8];
} record_t;
enum { RX_FRAME, TX_OK, TX_FAIL, TX_TIMEOUT };
typedef struct {
    bool active, foreign, seen[GRP_LAST+1];
    unsigned frames, f5, groups, cells, tried, fails;
    uint32_t last_rx, next, selected;
} probe_t;
void observe(probe_t *s, const record_t *rx);
bool request(probe_t *s, uint32_t now_ms, record_t *tx);
