// Tests of the engine. Runs on macOS and, built with MinGW, under Wine.
#include "../engine/unite.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
namespace fs = std::filesystem;
static int bad;
#define T(name, x) do { bool ok_ = (x); printf("%s %s\n", ok_ ? "ok  " : "FAIL", name); bad += !ok_; } while (0)
static int go(void*, int, uint64_t, uint64_t) { return 0; }
struct Disk { std::vector<char> d; int writes = 0, fail = -1; bool rot = false, touched = false; };
static int dw(void* c, uint64_t at, const void* p, uint32_t n) { auto& k = *(Disk*)c; k.touched = true; if (at % 4096 || n % 4096 || (uintptr_t)p % 4096 || at + n > k.d.size() || k.writes++ == k.fail) return 0; memcpy(&k.d[at], p, n); if (k.rot && at) k.d[at + 9] ^= 1; return 1; }
static int dr(void* c, uint64_t at, void* p, uint32_t n) { auto& k = *(Disk*)c; if (at + n > k.d.size()) return 0; memcpy(p, &k.d[at], n); return 1; }
static int df(void*) { return 1; }
static uf_disk disk(Disk& k) { return {&k, k.d.size(), dw, dr, df}; }
static std::vector<char> slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static void spit(const fs::path& p, const std::vector<char>& d) { std::ofstream(p, std::ios::binary).write(d.data(), (std::streamsize)d.size()); }
struct Stop { int phase; };
static int stop(void* c, int ph, uint64_t, uint64_t) { return ph == ((Stop*)c)->phase; }
int main(int, char** v) { // v[1]: folder with a good set, v[2]: the whole file
    std::string dir = v[1]; auto whole = slurp(v[2]); int e; const size_t N = whole.size();
    uf_set* s = uf_open(dir.c_str(), &e);
    T("opens the set", s && !e && uf_parts(s) == 4 && uf_size(s) == N);
    if (!s) return 1;
    std::string p2 = dir + "/" + uf_name(s) + ".002", sum = dir + "/" + uf_name(s) + ".sha256";
    T("checks it", uf_check(s, go, nullptr) == UF_OK);
    std::string out = dir + "/joined \xC3\xB1.bin"; fs::path outp(std::u8string(out.begin(), out.end()));
    T("joins it, same bytes", uf_join(s, out.c_str(), go, nullptr) == UF_OK && slurp(outp) == whole);
    T("never writes over a file", uf_join(s, out.c_str(), go, nullptr) == UF_EXISTS && slurp(outp) == whole);
    fs::remove(outp);
    for (int ph : {UF_CHECKING, UF_WRITING, UF_VERIFYING}) { Stop c{ph}; T("cancel leaves no file", uf_join(s, out.c_str(), stop, &c) == UF_CANCELED && !fs::exists(outp) && !fs::exists(fs::path(outp) += ".tmp")); }
    size_t room = (N + 4095) / 4096 * 4096;
    { Disk k; k.d.assign(room + 8192, 7); auto d = disk(k); T("flashes, same bytes", uf_flash(s, &d, go, nullptr) == UF_OK && !memcmp(k.d.data(), whole.data(), N) && k.d[room] == 7); }
    { Disk k; k.d.assign(room - 4096, 7); auto d = disk(k); T("small disk is not touched", uf_flash(s, &d, go, nullptr) == UF_SMALL && !k.touched); }
    { Disk k; k.d.assign(room, 7); k.rot = true; auto d = disk(k); T("notices a disk that lies", uf_flash(s, &d, go, nullptr) == UF_VERIFY); }
    { Disk k; k.d.assign(room, 7); k.fail = 2; auto d = disk(k); T("reports a write error, start left empty", uf_flash(s, &d, go, nullptr) == UF_WRITE && k.d[0] == 0 && k.d[511] == 0); }
    { Disk k; k.d.assign(room, 7); Stop c{UF_CHECKING}; auto d = disk(k); T("cancel while checking does not touch the disk", uf_flash(s, &d, stop, &c) == UF_CANCELED && !k.touched); }
    auto good = slurp(p2); auto list = slurp(sum);
    auto damaged = [&](const char* t, std::vector<char> x) { spit(p2, x); uf_set* q = uf_open(dir.c_str(), &e); Disk k; k.d.assign(room + 8192, 7); auto d = disk(k); int r = q ? uf_flash(q, &d, go, nullptr) : e; T(t, r == UF_DAMAGED && !k.touched && strstr(uf_detail(), ".002")); uf_close(q); };
    { auto x = good; x[x.size() / 2] ^= 1; damaged("one flipped bit: disk not touched, says which part", x); }
    { auto x = good; x.pop_back(); damaged("cut part: disk not touched", x); }
    damaged("wrong part: disk not touched", slurp(dir + "/" + uf_name(s) + ".001"));
    fs::remove(p2); T("missing part", !uf_open(dir.c_str(), &e) && e == UF_MISSING && strstr(uf_detail(), ".002")); spit(p2, good);
    auto lst = [&](const char* t, const std::string& x, int want) { spit(sum, {x.begin(), x.end()}); uf_set* q = uf_open(dir.c_str(), &e); T(t, !q && e == want); uf_close(q); };
    std::string l(list.begin(), list.end()), h(64, 'a');
    lst("empty list", "", UF_BAD_LIST); lst("garbage list", std::string(500, 'z'), UF_BAD_LIST);
    lst("list with a path outside", l + h + "  ../../etc/passwd\n", UF_BAD_LIST);
    lst("list without the whole file", h + "  x.001\n", UF_BAD_LIST);
    { std::string c; for (char ch : l) { if (ch == '\n') c += '\r'; c += ch; } spit(sum, {c.begin(), c.end()}); uf_set* q = uf_open(dir.c_str(), &e); T("list with Windows line ends", q); uf_close(q); }
    spit(sum, list); spit(dir + "/other.sha256", list); T("two versions in one folder", !uf_open(dir.c_str(), &e) && e == UF_BAD_LIST); fs::remove(dir + "/other.sha256");
    fs::remove(sum); T("no list", !uf_open(dir.c_str(), &e) && e == UF_NO_LIST); spit(sum, list);
    uf_close(s); printf("%s\n", bad ? "THERE ARE FAILURES" : "all good"); return bad != 0;
}
