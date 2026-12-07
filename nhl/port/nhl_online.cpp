/* NHL: trust a self-hosted online server.
 *
 * The game's TLS layer accepts a server certificate only if it chains to one of
 * six authorities compiled into the program. A replacement server cannot have
 * such a certificate, so with NHL_ONLINE_CA=<file> ([online] ca in
 * nhl_settings.ini) one slot of that table is overwritten in guest memory with
 * the authority the server created for itself. The program file on disk is not
 * touched, and without the setting nothing happens.
 *
 * The file is the server's public export, key=value lines:
 *   country, state, city, organization, unit, common_name, exponent (hex),
 *   modulus (hex)
 *
 * Addresses are those of the 1.01 program; the slot's current contents are
 * checked first and anything unexpected is left alone. */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

extern "C" uint8_t* vm_base;   /* guest memory; guest words are big-endian */

namespace {

uint8_t* vm_ptr8(uint32_t ea) { return vm_base + ea; }
uint32_t vm_read32(uint32_t ea)
{
    const uint8_t* p = vm_base + ea;
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
void vm_write32(uint32_t ea, uint32_t v)
{
    uint8_t* p = vm_base + ea;
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}

/* Trust-table entry (big-endian): six name fields, then flags, modulus size,
 * modulus pointer, exponent size, exponent bytes. */
constexpr uint32_t kSlot        = 0x02240004u;   /* the slot that is replaced */
constexpr uint32_t kOffCountry  = 0,   kLenShort = 32;
constexpr uint32_t kOffState    = 32;
constexpr uint32_t kOffCity     = 64;
constexpr uint32_t kOffOrg      = 96;
constexpr uint32_t kOffUnit     = 128, kLenUnit = 256;
constexpr uint32_t kOffCommon   = 384, kLenCommon = 64;
constexpr uint32_t kOffModSize  = 452;
constexpr uint32_t kOffModPtr   = 456;
constexpr uint32_t kOffExpSize  = 460;
constexpr uint32_t kOffExp      = 464, kLenExp = 16;
constexpr uint32_t kModSize     = 256;
constexpr uint32_t kModPtr      = 0x01B4E070u;
constexpr char     kExpectName[] = "GOS 2013 Certificate Authority";

bool parse_hex(const std::string& s, std::vector<uint8_t>& out)
{
    if (s.empty() || s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        char pair[3] = { s[i], s[i + 1], 0 };
        char* end = nullptr;
        const unsigned long v = strtoul(pair, &end, 16);
        if (end != pair + 2) return false;
        out.push_back(static_cast<uint8_t>(v));
    }
    return true;
}

void put_text(uint32_t ea, uint32_t len, const std::string& s)
{
    uint8_t* p = vm_ptr8(ea);
    memset(p, 0, len);
    memcpy(p, s.data(), s.size() < len - 1 ? s.size() : len - 1);
}

}  // namespace

extern "C" void nhl_online_boot(void)
{
    const char* path = getenv("NHL_ONLINE_CA");
    if (!path || !*path) return;

    std::ifstream in(path);
    if (!in) { printf("[online] CA file not readable: %s\n", path); return; }
    std::map<std::string, std::string> kv;
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    std::vector<uint8_t> mod, exp;
    if (!parse_hex(kv["modulus"], mod) || !parse_hex(kv["exponent"], exp) ||
        mod.size() != kModSize || exp.empty() || exp.size() > kLenExp ||
        kv["common_name"].empty()) {
        printf("[online] CA file rejected (need a %u-bit modulus, an exponent and a common_name): %s\n",
               kModSize * 8, path);
        return;
    }

    /* Only the program this was measured on. */
    if (strcmp(reinterpret_cast<const char*>(vm_ptr8(kSlot + kOffCommon)), kExpectName) != 0 ||
        vm_read32(kSlot + kOffModSize) != kModSize || vm_read32(kSlot + kOffModPtr) != kModPtr) {
        printf("[online] trust table not where expected, left as is\n");
        return;
    }

    put_text(kSlot + kOffCountry, kLenShort,  kv["country"]);
    put_text(kSlot + kOffState,   kLenShort,  kv["state"]);
    put_text(kSlot + kOffCity,    kLenShort,  kv["city"]);
    put_text(kSlot + kOffOrg,     kLenShort,  kv["organization"]);
    put_text(kSlot + kOffUnit,    kLenUnit,   kv["unit"]);
    put_text(kSlot + kOffCommon,  kLenCommon, kv["common_name"]);
    memcpy(vm_ptr8(kModPtr), mod.data(), kModSize);
    vm_write32(kSlot + kOffExpSize, static_cast<uint32_t>(exp.size()));
    memset(vm_ptr8(kSlot + kOffExp), 0, kLenExp);
    memcpy(vm_ptr8(kSlot + kOffExp), exp.data(), exp.size());
    printf("[online] trusting self-hosted authority \"%s\"\n", kv["common_name"].c_str());
}

/* The all-star game of an online league.
 *
 * Before a game, func_00218774(r3, team r4) checks each team's organisation
 * roster (LEAGUELOGIC::OrgRosterBrain: at least 18 skaters and 2 goalies, the
 * lines complete) and, when it fails, has the roster fixed (func_001CA938).
 * In an online league (the byte at 0x0240BD24 set) that roster is built from
 * the cached player records whose team is the team (func_0021DCB4: player
 * +0x66). The two all-star teams, 60 and 61, own no players - their players
 * stay with their clubs - so the check finds none, and the fixer then works on
 * the team's farm-club roster brain, which an all-star team (no AHL affiliate)
 * does not have: it writes through a NULL pointer, the game teams stay empty
 * and the simulation never ends. The all-star roster the game plays with
 * comes whole from the server (team/60/roster, team/61/roster), so for these
 * two teams the check is skipped in online leagues. Hook: tools/nhl_hooks.py
 * ALLSTAR-ROSTER at the entry of func_00218774. */
extern "C" int nhl_online_skip_roster_check(uint32_t team)
{
    if (vm_base[0x0240BD24] == 0) return 0;   /* offline league: the stock path */
    if (team != 60 && team != 61) return 0;
    fprintf(stderr, "[online] all-star team %u: organisation roster check skipped\n", team);
    fflush(stderr);
    return 1;
}
