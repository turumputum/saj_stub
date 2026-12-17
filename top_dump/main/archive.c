#include <string.h>
#include <stdio.h>
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "archive.h"

// Only program previously unused sectors. Interrupting power can lose the
// current sector. Never erase or overwrite recordings on this board.
typedef struct {
    uint32_t magic, session, count;
    record_t items[204];
    uint32_t crc;
} page_t;
_Static_assert(sizeof(page_t)==4096, "sector layout");
static const uint32_t MAGIC = 0x31504f54;
static page_t page, scratch;
static const esp_partition_t *part;
static unsigned limit, index_next;
static bool fault;

static bool read_page(unsigned n)
{
    if (esp_partition_read(part, n*sizeof(page), &scratch, sizeof(page)) == ESP_OK)
        return true;
    fault = true;
    return false;
}

static uint32_t checksum(const page_t *p)
{
    return esp_rom_crc32_le(0, (const uint8_t *)p, sizeof(page)-4);
}

void archive_init(void)
{
    part = esp_partition_find_first(0x40, 0, "capture");
    if (!part || part->address != 0x200000 || part->size != 0xc00000) {
        fault = true;
        return;
    }
    limit = part->size / sizeof(page);
    memset(&page, 0xff, sizeof(page));
    index_next = limit;
    while (index_next && read_page(index_next-1) && !memcmp(&page,&scratch,sizeof(page)))
        --index_next;
    page.count = 0;
}

unsigned archive_free(void) { return fault ? 0 : limit - index_next; }
bool archive_fault(void) { return fault; }

void archive_begin(uint32_t session)
{
    memset(&page, 0, sizeof(page));
    page.magic = MAGIC;
    page.session = session;
}

void archive_flush(void)
{
    if (!page.count) return;
    page.crc = checksum(&page);
    if (!archive_free() ||
        esp_partition_write(part, index_next*sizeof(page), &page, sizeof(page)) != ESP_OK)
        fault = true;
    else ++index_next;
    page.count = 0;
    memset(page.items,0,sizeof(page.items));
}

void archive_add(const record_t *item)
{
    if (!archive_free()) { fault = true; return; }
    page.items[page.count++] = *item;
    if (page.count == 204) archive_flush();
}

bool archive_dump(bool (*write_line)(const char *), bool (*emit)(const record_t *))
{
    char line[100];
    unsigned bad = 0, total = 0;
    uint32_t last = 0;
    for (unsigned i=0; i<index_next; ++i) {
        if (!read_page(i) || scratch.magic!=MAGIC || !scratch.count ||
            scratch.count>204 || scratch.crc!=checksum(&scratch)) { ++bad; continue; }
        if (last != scratch.session) {
            last = scratch.session;
            snprintf(line,sizeof(line),"SESSION %08lX\r\n",(unsigned long)last);
            if (!write_line(line)) return false;
        }
        for (unsigned j=0; j<scratch.count; ++j) {
            if (!emit(&scratch.items[j])) return false;
            total++;
        }
    }
    snprintf(line,sizeof(line),"DUMP_END records=%u bad_pages=%u\r\n",total,bad);
    return write_line(line);
}
