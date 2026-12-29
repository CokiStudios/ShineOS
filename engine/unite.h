// Shine Unite and Flash: checks the parts, joins them and writes them to a disk.
// Knows nothing about windows or how a disk is opened. Same code on macOS and Windows.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { UF_OK = 0, UF_NO_LIST, UF_BAD_LIST, UF_MISSING, UF_DAMAGED, UF_READ, UF_WRITE, UF_SMALL, UF_VERIFY, UF_CANCELED, UF_EXISTS };
enum { UF_CHECKING = 0, UF_WRITING, UF_VERIFYING };
typedef struct uf_set uf_set;
// Return nonzero to cancel
typedef int (*uf_progress)(void* ctx, int phase, uint64_t done, uint64_t total);

// Where the bytes go. Offsets and sizes are always multiples of 4096.
typedef struct {
    void* ctx;
    uint64_t size; // room in bytes, 0 = no limit
    int (*write)(void* ctx, uint64_t at, const void* data, uint32_t n); // 1 = ok
    int (*read)(void* ctx, uint64_t at, void* data, uint32_t n);
    int (*flush)(void* ctx);
} uf_disk;

// folder (UTF-8) has NAME.sha256 and NAME.001, NAME.002... On error, uf_detail says which file.
uf_set* uf_open(const char* folder, int* error);
void uf_close(uf_set*);
const char* uf_name(const uf_set*);   // ShineOS-1.0-amd64.iso
int uf_parts(const uf_set*);
uint64_t uf_size(const uf_set*);
const char* uf_detail(void);

int uf_check(uf_set*, uf_progress, void* ctx);
// Both run uf_check first: nothing is written if a part is missing or damaged.
int uf_join(uf_set*, const char* output, uf_progress, void* ctx);
int uf_flash(uf_set*, const uf_disk*, uf_progress, void* ctx);
#ifdef __cplusplus
}
#endif
