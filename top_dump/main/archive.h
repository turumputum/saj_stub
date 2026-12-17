#pragma once
#include "probe.h"
void archive_init(void);
unsigned archive_free(void);
void archive_begin(uint32_t session);
void archive_add(const record_t *item);
void archive_flush(void);
bool archive_fault(void);
bool archive_dump(bool (*write_line)(const char *), bool (*emit)(const record_t *));
