/* [NHL-LC] The server's roster for online games outside leagues.
 *
 * The game compares the version of the roster in memory with the one the server names (config OSDK_ROSTER,
 * func_00F1C448) and on a difference offers "a roster update": it downloads the server's file and puts it into the
 * running database (func_00F1C31C). EA's file was a memory image of the save group "rosterupdate" (35 of a roster's
 * 39 tables), its version 54 characters of table checksums. Our server has neither: it sends the roster save it
 * makes leagues from, and names it "lc-<checksum of the file>". Here the save is converted as every roster the game
 * loads (nhl_roster.cpp) and its tables go into the image the game's own save function makes of the group.
 *
 * The game reads its download 4096 bytes a frame, 10 s for a roster at 60 fps. So the check fetches the file itself
 * (under a second) and the player is not asked; the game's own way is left for when that fails.
 *
 * The file is kept in dev_hdd0/lc_rosters. The next time the game goes online it is loaded from there; nothing changes in the player's saved rosters. The version players send each other is the game's own.
 * In an online league nothing is touched: its roster comes from the league.
 * Hooks: tools/nhl_hooks.py ROSTER-CHECK, ROSTER-UPDATE. */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "ppu_recomp.h"

extern "C" uint8_t* vm_base;
extern "C" void ps3_fs_translate(const char* guest, char* out, size_t cap);
extern "C" const char* nhl_roster_last_error;
/* nhl_roster.cpp: the tables of roster file `f`, as the game would load it, into the group image `img`. */
int nhl_roster_into_group(const uint8_t* f, size_t n, std::vector<uint8_t>& img);
/* nhl_online.cpp */
std::string nhl_online_get(const char* ip, const std::string& path, size_t most);
int nhl_roster_same_rows(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);

#ifndef DRAIN_TRAMPOLINE
extern "C" { extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); }
#define DRAIN_TRAMPOLINE(ctx) do { \
    while (g_trampoline_fn) { void (*_tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; _tf((void*)(ctx)); } \
} while (0)
#endif

namespace {

uint32_t rd32(uint32_t a) { const uint8_t* p = vm_base + a; return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
void wr32(uint32_t a, uint32_t v) { uint8_t* p = vm_base + a; p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

const uint32_t kManager = 0x0220804C;      /* -> the database manager */
const uint32_t kGroups = 0x01ACF1A8;       /* the save groups; "rosterupdate": hash at +0x6C, name at +0x70 */
const uint32_t kCheckSwitch = 0x02329304 + 0x1D;   /* tweak gEnableRosterDownload: off, any version passes */
const uint32_t kOnlineLeague = 0x0240BD24;

std::string g_failed;    /* a version that could not be loaded: not asked for again */
std::string g_loaded;    /* the server version in memory, and the game's own version of it */
std::string g_native;

std::string guest_text(uint32_t a, size_t cap)
{
    std::string s;
    if (a >= 0x10000 && a < 0xF0000000u) for (size_t i = 0; i < cap && vm_base[a + i]; i++) s += (char)vm_base[a + i];
    return s;
}

/* Calls of the game's functions from a hook: a stack frame of our own, every register put back at the end. */
struct Guest {
    ppu_context* c;
    uint64_t regs[32], lr, ctr;
    uint32_t cr;
    explicit Guest(ppu_context* ctx) : c(ctx), lr(ctx->lr), ctr(ctx->ctr), cr(ctx->cr)
    {
        for (int i = 0; i < 32; i++) regs[i] = c->gpr[i];
        c->gpr[1] -= 0x200;
        wr32(sp(), 0); wr32(sp() + 4, (uint32_t)regs[1]);
    }
    ~Guest() { for (int i = 0; i < 32; i++) c->gpr[i] = regs[i]; c->lr = lr; c->ctr = ctr; c->cr = cr; }
    uint32_t sp() const { return (uint32_t)c->gpr[1]; }
    uint32_t call(void (*f)(ppu_context*), uint64_t a3 = 0, uint64_t a4 = 0, uint64_t a5 = 0, uint64_t a6 = 0, uint64_t a7 = 0, uint64_t a8 = 0)
    {
        c->gpr[3] = a3; c->gpr[4] = a4; c->gpr[5] = a5; c->gpr[6] = a6; c->gpr[7] = a7; c->gpr[8] = a8;
        c->lr = 0x00F1C3A8;   /* only a return address for the callee */
        f(c); DRAIN_TRAMPOLINE(c);
        return (uint32_t)c->gpr[3];
    }
    uint32_t group()
    {
        const uint32_t db = rd32(call(func_003D8C80) + 4);
        return call(func_00DBE67C, db, (uint64_t)(int64_t)(int32_t)rd32(kGroups + 0x6C));
    }
    std::string version()
    {
        memset(vm_base + sp() + 0x100, 0, 0x40);
        call(func_003E0EA4, rd32(kManager), sp() + 0x100, 0x40);
        return guest_text(sp() + 0x100, 0x3F);
    }
    std::vector<uint8_t> save(uint32_t buf, uint32_t size)
    {
        wr32(sp() + 0x80, size);
        call(func_00DC387C, group(), buf, sp() + 0x80);
        return std::vector<uint8_t>(vm_base + buf, vm_base + buf + size);
    }
    void load(uint32_t buf, const std::vector<uint8_t>& img)
    {
        memcpy(vm_base + buf, img.data(), img.size());
        call(func_003E05FC, rd32(kManager), buf);
    }
};

/* Puts a roster file into the running database. */
bool load_roster(Guest& g, const std::string& id, const std::vector<uint8_t>& file)
{
    const uint32_t group = g.group();
    const uint32_t size = group ? g.call(func_00DC3478, group) : 0;
    if (size < 0x1000 || size > 0x2000000) { printf("[online] roster update: no save group (%u bytes)\n", size); return false; }
    const uint32_t buf = g.call(func_016E1028, size, 0xF, 0x01BA4C3C, 0, 0x10, 0);
    if (!buf) { printf("[online] roster update: no memory for %u bytes\n", size); return false; }
    const std::string was = g.version();
    const std::vector<uint8_t> before = g.save(buf, size);
    std::vector<uint8_t> img = before;
    bool ok = nhl_roster_into_group(file.data(), file.size(), img) != 0;
    if (!ok) printf("[online] roster update: %s\n", nhl_roster_last_error);
    else {
        g.load(buf, img);
        ok = nhl_roster_same_rows(img, g.save(buf, size)) != 0;
        if (!ok) { printf("[online] roster update: %s, the old roster is back\n", nhl_roster_last_error); g.load(buf, before); }
    }
    if (ok) {
        g_loaded = id; g_native = g.version();
        printf("[online] roster update: %s loaded, %u bytes, version %s -> %s\n", id.c_str(), size, was.c_str(), g_native.c_str());
    }
    g.call(func_00010690, buf);
    fflush(stdout);
    return ok;
}

bool good_id(const std::string& id)   /* it becomes a file name */
{
    return id.size() > 3 && id.size() < 64 && id.compare(0, 3, "lc-") == 0 &&
           id.find_first_not_of("0123456789abcdef", 3) == std::string::npos;
}

std::filesystem::path stored(const std::string& id)
{
    char dir[1024] = "";
    ps3_fs_translate("/dev_hdd0/lc_rosters", dir, sizeof dir);
    return std::filesystem::path(dir) / (id + ".sav");
}

void keep(const std::string& id, const std::vector<uint8_t>& file)
{
    std::error_code ec;
    const std::filesystem::path path = stored(id);
    std::filesystem::create_directories(path.parent_path(), ec);
    if (FILE* f = fopen(path.string().c_str(), "wb")) {
        const bool wrote = fwrite(file.data(), 1, file.size(), f) == file.size();
        if ((fclose(f) != 0) || !wrote) std::filesystem::remove(path, ec);
    }
}

}  // namespace

/* Entry of func_00F1C448, r5 = the server's version. Sets the game's switch for the check: on, and the game
 * compares (they differ) and offers the update; off, it goes on. */
extern "C" void nhl_roster_update_check(ppu_context* ctx)
{
    vm_base[kCheckSwitch] = 0;
    const std::string id = guest_text((uint32_t)ctx->gpr[5], 64);
    if (!good_id(id) || id == g_failed || vm_base[kOnlineLeague]) return;
    Guest g(ctx);
    if (id == g_loaded && g.version() == g_native) return;
    std::vector<uint8_t> file;
    std::error_code ec;
    const std::filesystem::path path = stored(id);
    const uintmax_t n = std::filesystem::file_size(path, ec);
    if (!ec && n > 0 && n < 0x2000000)
        if (FILE* f = fopen(path.string().c_str(), "rb")) {
            file.resize((size_t)n);
            if (fread(file.data(), 1, file.size(), f) != file.size()) file.clear();
            fclose(f);
        }
    if (!file.empty() && load_roster(g, id, file)) return;
    printf("[online] roster update: the server has %s\n", id.c_str());
    fflush(stdout);
    if (const char* ip = getenv("PS3_NET_REDIRECT"); ip && *ip) {
        const std::string got = nhl_online_get(ip, "/osdk/roster/" + id, 0x2000000);
        printf("[online] roster update: fetched %zu bytes\n", got.size());
        fflush(stdout);
        if (!got.empty()) {
            file.assign(got.begin(), got.end());
            if (load_roster(g, id, file)) keep(id, file);
            else g_failed = id;
            return;
        }
    }
    vm_base[kCheckSwitch] = 1;
}

/* Entry of func_00F1C31C, r5 = the server's version, r6 / r7 = the downloaded file. 0: not ours, the game's way.
 * 1: done, r3 = 1 loaded, 0 not. */
extern "C" int nhl_roster_update_apply(ppu_context* ctx)
{
    const std::string id = guest_text((uint32_t)ctx->gpr[5], 64);
    const uint32_t data = (uint32_t)ctx->gpr[6], n = (uint32_t)ctx->gpr[7];
    if (!good_id(id)) return 0;
    bool ok = false;
    if (data >= 0x10000 && data < 0xF0000000u && n > 0x30 && n < 0x2000000) {
        const std::vector<uint8_t> file(vm_base + data, vm_base + data + n);
        { Guest g(ctx); ok = load_roster(g, id, file); }
        if (ok) keep(id, file);
    }
    if (!ok) g_failed = id;
    ctx->gpr[3] = ok ? 1 : 0;
    return 1;
}
