#ifndef NOPENUI_FONT_MEMORY_H
#define NOPENUI_FONT_MEMORY_H

#include <stddef.h>
#include <string.h>
#include FT_MODULE_H
#include FT_SYSTEM_H

#define FONT_POOL_BYTES (8u * 1024u * 1024u)

typedef union font_block font_block;
union font_block {
    max_align_t alignment;
    struct {
        size_t size;
        font_block *next, *prev;
        int available;
    } info;
};

typedef struct {
    struct FT_MemoryRec_ memory;
    union {
        max_align_t alignment;
        unsigned char bytes[FONT_POOL_BYTES];
    } storage;
} font_pool;

static void font_join(font_block *block)
{
    font_block *next = block->info.next;
    block->info.size += sizeof(*next) + next->info.size;
    block->info.next = next->info.next;
    if (block->info.next)
        block->info.next->info.prev = block;
}

static void *font_alloc(FT_Memory memory, long bytes)
{
    if (bytes <= 0 || (unsigned long)bytes > FONT_POOL_BYTES)
        return NULL;
    font_pool *pool = memory->user;
    size_t size = ((size_t)bytes + sizeof(font_block) - 1) / sizeof(font_block) * sizeof(font_block);
    for (font_block *block = (void *)pool->storage.bytes; block; block = block->info.next) {
        if (!block->info.available || size > block->info.size)
            continue;
        if (block->info.size >= size + 2 * sizeof(*block)) {
            font_block *tail = (void *)((unsigned char *)(block + 1) + size);
            tail->info.size = block->info.size - size - sizeof(*block);
            tail->info.available = 1;
            tail->info.prev = block;
            tail->info.next = block->info.next;
            if (tail->info.next)
                tail->info.next->info.prev = tail;
            block->info.next = tail;
            block->info.size = size;
        }
        block->info.available = 0;
        return block + 1;
    }
    return NULL;
}

static void font_free(FT_Memory memory, void *pointer)
{
    (void)memory;
    if (!pointer)
        return;
    font_block *block = (font_block *)pointer - 1;
    block->info.available = 1;
    if (block->info.next && block->info.next->info.available)
        font_join(block);
    if (block->info.prev && block->info.prev->info.available)
        font_join(block->info.prev);
}

static void *font_realloc(FT_Memory memory, long old_size, long new_size, void *pointer)
{
    if (pointer && new_size > 0 && (unsigned long)new_size <= ((font_block *)pointer - 1)->info.size)
        return pointer;
    void *result = font_alloc(memory, new_size);
    if (result && pointer) {
        memcpy(result, pointer, (size_t)old_size);
        font_free(memory, pointer);
    }
    return result;
}

static void font_pool_init(font_pool *pool)
{
    pool->memory = (struct FT_MemoryRec_){pool, font_alloc, font_free, font_realloc};
    font_block *first = (void *)pool->storage.bytes;
    *first = (font_block){.info = {.size = FONT_POOL_BYTES - sizeof(*first), .available = 1}};
}
#endif
