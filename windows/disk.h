#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "../engine/unite.h"
struct Disk { int number; std::wstring name; uint64_t size; std::wstring id; bool operator==(const Disk&) const = default; };
// USB sticks and cards only: never fixed disks, the Windows disk or the one with the parts
std::vector<Disk> list_disks(const std::wstring& parts_folder);
// Checks, locks, erases and writes. *busy tells apart "in use" from a write error.
int flash_disk(uf_set*, const Disk&, const std::wstring& parts_folder, uf_progress, void* ctx, bool* busy);
