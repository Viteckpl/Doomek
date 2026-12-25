// Bot memory: large tables of one map (in PSRAM on the board), freed together before the next one. Always zeroed.
#ifndef BOT_MEM_H
#define BOT_MEM_H
#include <stddef.h>
void *bot_alloc(size_t n);
void *bot_alloc_forever(size_t n);
void bot_free(void *p);
void bot_free_all(void);
size_t bot_mem_used(void);
#endif
