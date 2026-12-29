#pragma once
#include <stdint.h>
// Asks macOS (its own password window) for the raw disk. Returns a descriptor, -1 if refused.
int device_open(const char* path);
uint64_t device_size(int fd);
int device_write(void* fd, uint64_t at, const void* data, uint32_t n);
int device_read(void* fd, uint64_t at, void* data, uint32_t n);
int device_flush(void* fd);
