#include "probe.h"

void observe(probe_t *s, const record_t *rx)
{
    s->frames++;
    unsigned g = rx->data[0];
    if (rx->id != 0xf5 || !rx->ext || rx->rtr || rx->dlc != 8 || g == 0 || g > GRP_LAST) {
        s->foreign = true; // keep capturing, suppress any further probes
        return;
    }
    ++s->f5;
    s->last_rx = rx->us / 1000;
    if (!s->seen[g]) {
        ++s->groups;
        s->seen[g] = true;
        if (g >= 7 && g <= 0x22) s->cells += 3;
    }

}

bool request(probe_t *s, uint32_t now_ms, record_t *tx)
{
    // V9.8 p.19: CAN OK first, then communication flag.
    // 8-byte frame per p.1 or 3-byte payload per p.19. No other commands.
    if (!s->active || s->foreign || s->fails >= 8 || now_ms < 5000 ||
        now_ms >= RECORD_SECONDS*1000 || now_ms < s->next ||
        (s->f5 && now_ms - s->last_rx < 2500)) return false;
    static const uint8_t code[] = {0x1c, 0x1c, 0x10, 0x10};
    static const uint8_t len[]  = {8, 3, 8, 3};
    // If streaming stops, repeat the previous request first.
    unsigned index = s->tried % 4;
    if (s->f5 && s->selected && s->last_rx >= s->next - 2500)
        index = s->selected - 1;
    s->tried = index + 1;
    s->next = now_ms + 2500;
    s->selected = index + 1;
    *tx = (record_t){ .us = now_ms*1000, .id = 0xf4, .ext = 1, .dlc = len[index],
                      .data = {code[index], 0, 2} };
    return true;
}
