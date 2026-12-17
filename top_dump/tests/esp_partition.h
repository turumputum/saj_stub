#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct { uint32_t address, size; } esp_partition_t;
enum {ESP_OK=0};
const esp_partition_t *esp_partition_find_first(int type,int subtype,const char *label);
int esp_partition_read(const esp_partition_t *p,size_t offset,void *buf,size_t len);
int esp_partition_write(const esp_partition_t *p,size_t offset,const void *buf,size_t len);
