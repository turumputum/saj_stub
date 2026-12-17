#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "archive.h"
#include "esp_partition.h"

static const esp_partition_t area={0x200000,0xc00000};
static unsigned char flash[0xc00000];
static unsigned reads;
const esp_partition_t *esp_partition_find_first(int type,int subtype,const char *label) {
    assert(type==0x40 && !subtype && !strcmp(label,"capture"));
    return &area;
}
int esp_partition_read(const esp_partition_t *p,size_t offset,void *buf,size_t len) {
    assert(p==&area && offset+len<=sizeof(flash));
    memcpy(buf,flash+offset,len);
    return 0;
}
int esp_partition_write(const esp_partition_t *p,size_t offset,const void *buf,size_t len) {
    assert(p==&area && offset+len<=sizeof(flash));
    for(size_t i=0;i<len;i++) assert(flash[offset+i]==255);
    memcpy(flash+offset,buf,len);
    return 0;
}
static bool log_line(const char *s) { fputs(s,stdout);return true; }
static bool emit(const record_t *r) {
    assert(r->id==0xf5 && r->dlc==8 && r->data[0]==(r->us%84)+1);
    ++reads;
    return true;
}
int main(void) {
    memset(flash,255,sizeof(flash));
    archive_init();
    assert(archive_free()==3072);
    archive_begin(1);
    record_t r={.id=0xf5,.ext=1,.dlc=8};
    for(unsigned i=0;i<650;i++) {
        r.us=i; r.data[0]=(uint8_t)(i%84+1);
        archive_add(&r);
    }
    archive_flush();
    archive_init();
    assert(archive_free()==3068);
    archive_begin(2);
    archive_add(&r);archive_flush();
    assert(archive_dump(log_line,emit) && reads==651 && !archive_fault());
    reads=0;
    flash[4096+50]^=4;
    archive_init();
    assert(archive_free()==3067);
    assert(archive_dump(log_line,emit) && reads==447);
    puts("PASS archive: flash append, reboot, multi-session replay, CRC rejection");
    return 0;
}
