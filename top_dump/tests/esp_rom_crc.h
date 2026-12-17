#pragma once
#include <stdint.h>
static inline uint32_t esp_rom_crc32_le(uint32_t c,const uint8_t *p,uint32_t n) {
    c=~c;
    while(n--) {
        c^= *p++;
        for(int i=0;i<8;i++) c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
}
