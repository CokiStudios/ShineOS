#include "unite.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <io.h>
#include <malloc.h>
#else
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <unistd.h>
#endif
namespace fs = std::filesystem;
static constexpr uint32_t BLOCK = 4u << 20, SECTOR = 4096;
static thread_local std::string g_detail;

static fs::path path_of(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
static std::string text_of(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

class Sha {
public:
    Sha() {
#ifdef _WIN32
        ok_ = !BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) && !BCryptCreateHash(alg_, &h_, nullptr, 0, nullptr, 0, 0);
#else
        CC_SHA256_Init(&c_);
#endif
    }
    ~Sha() {
#ifdef _WIN32
        if (h_) BCryptDestroyHash(h_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
#endif
    }
    Sha(const Sha&) = delete;
    Sha& operator=(const Sha&) = delete;
    void add(const void* p, uint32_t n) {
#ifdef _WIN32
        ok_ = ok_ && !BCryptHashData(h_, (PUCHAR)p, n, 0);
#else
        CC_SHA256_Update(&c_, p, n);
#endif
    }
    std::string hex() {
        unsigned char d[32] = {};
#ifdef _WIN32
        if (!ok_ || BCryptFinishHash(h_, d, 32, 0)) return "error";
#else
        CC_SHA256_Final(d, &c_);
#endif
        char s[65];
        for (int i = 0; i < 32; i++) snprintf(s + i * 2, 3, "%02x", d[i]);
        return s;
    }
private:
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE h_ = nullptr;
    bool ok_ = false;
#else
    CC_SHA256_CTX c_;
#endif
};

// Raw disks want aligned memory
struct Buffer {
    char* p;
#ifdef _WIN32
    Buffer() : p((char*)_aligned_malloc(BLOCK, SECTOR)) { if (!p) throw std::bad_alloc(); }
    ~Buffer() { _aligned_free(p); }
#else
    Buffer() : p((char*)aligned_alloc(SECTOR, BLOCK)) { if (!p) throw std::bad_alloc(); }
    ~Buffer() { free(p); }
#endif
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
};

struct Part { fs::path path; std::string sha; uint64_t size; };
struct uf_set { std::string name, sha; std::vector<Part> parts; uint64_t size = 0; };

// Reads the parts as if they were one file
class Reader {
public:
    explicit Reader(const uf_set& s) : s_(s) {}
    bool read(uint64_t at, char* out, uint32_t n) {
        while (n) {
            size_t i = 0;
            uint64_t start = 0;
            while (i < s_.parts.size() && at >= start + s_.parts[i].size) start += s_.parts[i++].size;
            if (i == s_.parts.size()) return false;
            if (i != open_) {
                f_.close(); f_.clear();
                f_.open(s_.parts[i].path, std::ios::binary);
                open_ = i;
            }
            uint32_t k = (uint32_t)std::min<uint64_t>(n, start + s_.parts[i].size - at);
            f_.seekg((std::streamoff)(at - start));
            if (!f_.read(out, k)) { g_detail = text_of(s_.parts[i].path.filename()); return false; }
            at += k; out += k; n -= k;
        }
        return true;
    }
private:
    const uf_set& s_;
    std::ifstream f_;
    size_t open_ = SIZE_MAX;
};

static int open_set(const fs::path& dir, uf_set& s) {
    std::error_code ec;
    fs::path list;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        auto name = text_of(it->path().filename());
        if (name[0] == '.' || it->path().extension() != ".sha256") continue; // ._ files from macOS
        if (!list.empty()) { g_detail = name; return UF_BAD_LIST; } // two versions together
        list = it->path();
    }
    if (list.empty()) return UF_NO_LIST;
    s.name = text_of(list.stem());
    g_detail = text_of(list.filename());
    if (fs::file_size(list, ec) > 65536 || ec) return UF_BAD_LIST;
    std::ifstream f(list, std::ios::binary);
    std::map<std::string, std::string> sums;
    for (std::string line; std::getline(f, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        if (line.size() < 67 || line[64] != ' ' || line.find_first_not_of("0123456789abcdef") != 64) return UF_BAD_LIST;
        if (!sums.emplace(line.substr(66), line.substr(0, 64)).second) return UF_BAD_LIST;
    }
    if (!sums.count(s.name)) return UF_BAD_LIST;
    s.sha = sums[s.name];
    for (size_t i = 1; i < sums.size(); i++) {
        char ext[8];
        snprintf(ext, sizeof(ext), ".%03u", (unsigned)i);
        std::string n = s.name + ext; // names come from here, never from the list: no paths outside the folder
        if (!sums.count(n)) return UF_BAD_LIST;
        Part p{dir / path_of(n), sums[n], 0};
        p.size = fs::file_size(p.path, ec);
        if (ec || !p.size) { g_detail = n; return UF_MISSING; }
        s.size += p.size;
        s.parts.push_back(p);
    }
    return s.parts.empty() ? UF_BAD_LIST : UF_OK;
}

uf_set* uf_open(const char* folder, int* error) {
    g_detail.clear();
    auto s = std::make_unique<uf_set>();
    try { *error = open_set(path_of(folder), *s); } catch (...) { *error = UF_READ; }
    return *error ? nullptr : s.release();
}
void uf_close(uf_set* s) { delete s; }
const char* uf_name(const uf_set* s) { return s->name.c_str(); }
int uf_parts(const uf_set* s) { return (int)s->parts.size(); }
uint64_t uf_size(const uf_set* s) { return s->size; }
const char* uf_detail(void) { return g_detail.c_str(); }

static int check(uf_set* s, uf_progress say, void* ctx) {
    Buffer b;
    Reader r(*s);
    Sha all;
    uint64_t at = 0;
    for (auto& p : s->parts) {
        Sha one;
        for (uint64_t left = p.size; left;) {
            uint32_t n = (uint32_t)std::min<uint64_t>(left, BLOCK);
            if (!r.read(at, b.p, n)) return UF_READ;
            one.add(b.p, n); all.add(b.p, n);
            at += n; left -= n;
            if (say(ctx, UF_CHECKING, at, s->size)) return UF_CANCELED;
        }
        if (one.hex() != p.sha) { g_detail = text_of(p.path.filename()); return UF_DAMAGED; }
    }
    g_detail = s->name;
    return all.hex() == s->sha ? UF_OK : UF_DAMAGED;
}

static int flash(uf_set* s, const uf_disk* d, uf_progress say, void* ctx) {
    if (d->size && d->size < (s->size + SECTOR - 1) / SECTOR * SECTOR) return UF_SMALL;
    if (int e = check(s, say, ctx)) return e;
    Buffer b;
    Reader r(*s);
    uint64_t done = 0;
    auto put = [&](uint64_t at) {
        uint32_t n = (uint32_t)std::min<uint64_t>(s->size - at, BLOCK), full = (n + SECTOR - 1) / SECTOR * SECTOR;
        if (!r.read(at, b.p, n)) return (int)UF_READ;
        memset(b.p + n, 0, full - n);
        if (!d->write(d->ctx, at, b.p, full)) return (int)UF_WRITE;
        done += n;
        return say(ctx, UF_WRITING, done, s->size) ? (int)UF_CANCELED : (int)UF_OK;
    };
    // The start goes last: a half written disk never looks like a good one
    memset(b.p, 0, BLOCK);
    if (!d->write(d->ctx, 0, b.p, (uint32_t)std::min<uint64_t>(BLOCK, (s->size + SECTOR - 1) / SECTOR * SECTOR))) return UF_WRITE;
    for (uint64_t at = BLOCK; at < s->size; at += BLOCK)
        if (int e = put(at)) return e;
    if (int e = put(0)) return e;
    if (!d->flush(d->ctx)) return UF_WRITE;
    Sha back;
    for (uint64_t at = 0; at < s->size;) {
        uint32_t n = (uint32_t)std::min<uint64_t>(s->size - at, BLOCK);
        if (!d->read(d->ctx, at, b.p, (n + SECTOR - 1) / SECTOR * SECTOR)) return UF_VERIFY;
        back.add(b.p, n);
        at += n;
        if (say(ctx, UF_VERIFYING, at, s->size)) return UF_CANCELED;
    }
    return back.hex() == s->sha ? UF_OK : UF_VERIFY;
}

static int file_write(void* c, uint64_t at, const void* p, uint32_t n) {
    auto& f = *(std::fstream*)c;
    f.seekp((std::streamoff)at);
    return (bool)f.write((const char*)p, n);
}
static int file_read(void* c, uint64_t at, void* p, uint32_t n) {
    auto& f = *(std::fstream*)c;
    f.seekg((std::streamoff)at);
    return (bool)f.read((char*)p, n);
}
static int file_flush(void* c) { return (bool)((std::fstream*)c)->flush(); }

int uf_check(uf_set* s, uf_progress say, void* ctx) { try { return check(s, say, ctx); } catch (...) { return UF_READ; } }
int uf_flash(uf_set* s, const uf_disk* d, uf_progress say, void* ctx) { try { return flash(s, d, say, ctx); } catch (...) { return UF_WRITE; } }
int uf_join(uf_set* s, const char* output, uf_progress say, void* ctx) {
    std::error_code ec;
    try {
        fs::path out = path_of(output), tmp = out;
        tmp += ".tmp";
        if (fs::exists(out)) return UF_EXISTS; // never writes over a file
        if (fs::exists(tmp)) return UF_EXISTS;
        auto room = fs::space(fs::absolute(out).parent_path(), ec);
        if (!ec && room.available < s->size + BLOCK) return UF_SMALL;
        int e;
        {
            std::fstream f(tmp, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
            if (!f) return UF_WRITE;
            uf_disk d{&f, 0, file_write, file_read, file_flush};
            e = flash(s, &d, say, ctx);
        }
        if (!e) { fs::resize_file(tmp, s->size, ec); if (!ec) fs::rename(tmp, out, ec); if (ec) e = UF_WRITE; }
        if (e) fs::remove(tmp, ec);
        return e;
    } catch (...) { return UF_WRITE; }
}
