#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t id;
    bool ext;
    bool rtr;
    uint8_t dlc;
    uint8_t data[8];
} can_packet_t;

enum { MAX_REPLIES = 14 };

// Only replies to Pylon HV information requests. No power-control commands.
unsigned pylon_reply(const can_packet_t *req, uint8_t addr, bool extra, uint8_t seconds,
                     can_packet_t out[MAX_REPLIES]);
