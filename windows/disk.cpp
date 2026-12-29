#include "disk.h"
#include <winioctl.h>
#include <algorithm>
#include <set>

struct Handle {
    HANDLE h;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(Handle&& o) noexcept : h(o.h) { o.h = INVALID_HANDLE_VALUE; }
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};
static Handle open(const std::wstring& path, DWORD access, DWORD flags = 0) {
    return Handle(CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, flags, nullptr));
}
static std::wstring drive(int n) { return L"\\\\.\\PhysicalDrive" + std::to_wstring(n); }

static std::set<int> disks_of_volume(HANDLE v) {
    std::set<int> r;
    alignas(VOLUME_DISK_EXTENTS) char b[1024];
    DWORD n;
    if (DeviceIoControl(v, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, b, sizeof(b), &n, nullptr)) {
        auto e = (VOLUME_DISK_EXTENTS*)b;
        for (DWORD i = 0; i < e->NumberOfDiskExtents; i++) r.insert((int)e->Extents[i].DiskNumber);
    }
    return r;
}
static std::set<int> disks_of_path(const std::wstring& path) {
    wchar_t mount[MAX_PATH], vol[64];
    if (path.empty() || !GetVolumePathNameW(path.c_str(), mount, MAX_PATH) || !GetVolumeNameForVolumeMountPointW(mount, vol, 64)) return {};
    std::wstring v = vol;
    v.pop_back(); // without the final backslash it names the device
    Handle h = open(v, 0);
    return h ? disks_of_volume(h.h) : std::set<int>{};
}
static std::wstring wide(const char* s) {
    std::wstring w;
    for (; *s; s++) w += (wchar_t)(unsigned char)*s;
    while (!w.empty() && w.back() == ' ') w.pop_back();
    while (!w.empty() && w.front() == ' ') w.erase(0, 1);
    return w;
}
static bool describe(int number, Disk& d) {
    Handle h = open(drive(number), 0);
    if (!h) return false;
    STORAGE_PROPERTY_QUERY q = {StorageDeviceProperty, PropertyStandardQuery, {0}};
    alignas(STORAGE_DEVICE_DESCRIPTOR) char b[2048] = {}, g[512] = {};
    DWORD n;
    if (!DeviceIoControl(h.h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), b, sizeof(b) - 1, &n, nullptr)) return false;
    auto p = (STORAGE_DEVICE_DESCRIPTOR*)b;
    if (!p->RemovableMedia || (p->BusType != BusTypeUsb && p->BusType != BusTypeSd && p->BusType != BusTypeMmc)) return false;
    if (!DeviceIoControl(h.h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, g, sizeof(g), &n, nullptr)) return false;
    auto text = [&](DWORD at) { return at && at < sizeof(b) ? wide(b + at) : std::wstring(); };
    d.number = number;
    d.size = (uint64_t)((DISK_GEOMETRY_EX*)g)->DiskSize.QuadPart;
    d.name = text(p->VendorIdOffset);
    auto product = text(p->ProductIdOffset);
    if (!product.empty()) d.name += (d.name.empty() ? L"" : L" ") + product;
    if (d.name.empty()) d.name = L"USB";
    d.id = text(p->SerialNumberOffset);
    return d.size > 0;
}
std::vector<Disk> list_disks(const std::wstring& parts) {
    wchar_t win[MAX_PATH] = L"";
    GetWindowsDirectoryW(win, MAX_PATH);
    auto never = disks_of_path(win);
    never.merge(disks_of_path(parts));
    std::vector<Disk> r;
    for (int i = 0; i < 64; i++) {
        Disk d;
        if (!never.count(i) && describe(i, d)) r.push_back(d);
    }
    return r;
}

static int move(void* c, uint64_t at, void* p, uint32_t n, bool write) {
    HANDLE h = *(HANDLE*)c;
    LARGE_INTEGER o;
    o.QuadPart = (LONGLONG)at;
    DWORD k = 0;
    return SetFilePointerEx(h, o, nullptr, FILE_BEGIN) && (write ? WriteFile(h, p, n, &k, nullptr) : ReadFile(h, p, n, &k, nullptr)) && k == n;
}
static int dev_write(void* c, uint64_t at, const void* p, uint32_t n) { return move(c, at, (void*)p, n, true); }
static int dev_read(void* c, uint64_t at, void* p, uint32_t n) { return move(c, at, p, n, false); }
static int dev_flush(void* c) { return FlushFileBuffers(*(HANDLE*)c) != 0; }

// Every volume on the disk, locked and dismounted. They stay locked while the handles live.
static bool lock_volumes(int number, std::vector<Handle>& held) {
    wchar_t name[128];
    HANDLE f = FindFirstVolumeW(name, 128);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        std::wstring v = name;
        v.pop_back();
        Handle probe = open(v, 0);
        if (!probe || !disks_of_volume(probe.h).count(number)) continue;
        Handle h = open(v, GENERIC_READ | GENERIC_WRITE);
        DWORD n;
        bool locked = false;
        for (int i = 0; h && i < 20 && !(locked = DeviceIoControl(h.h, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &n, nullptr)); i++) Sleep(150);
        if (!locked || !DeviceIoControl(h.h, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &n, nullptr)) { ok = false; break; }
        held.push_back(std::move(h));
    } while (FindNextVolumeW(f, name, 128));
    FindVolumeClose(f);
    return ok;
}

int flash_disk(uf_set* s, const Disk& d, const std::wstring& parts, uf_progress say, void* ctx, bool* busy) {
    *busy = false;
    if (d.size < uf_size(s)) return UF_SMALL;
    auto now = list_disks(parts); // the same disk must still be there: numbers get reused
    if (std::find(now.begin(), now.end(), d) == now.end()) return UF_WRITE;
    std::vector<Handle> held;
    if (!lock_volumes(d.number, held)) { *busy = true; return UF_WRITE; }
    Handle h = open(drive(d.number), GENERIC_READ | GENERIC_WRITE, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH);
    if (!h) { *busy = true; return UF_WRITE; }
    DWORD n;
    // uf_flash checks every part before the disk loses anything
    uf_disk out = {&h.h, d.size, dev_write, dev_read, dev_flush};
    int e = uf_flash(s, &out, say, ctx);
    if (!e) {
        DeviceIoControl(h.h, IOCTL_DISK_UPDATE_PROPERTIES, nullptr, 0, nullptr, 0, &n, nullptr);
        DeviceIoControl(h.h, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &n, nullptr);
    }
    return e;
}
