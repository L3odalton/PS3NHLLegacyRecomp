/* NHL: trust a self-hosted online server.
 *
 * The game's TLS layer accepts a server certificate only if it chains to one of
 * six authorities compiled into the program. A replacement server cannot have
 * such a certificate, so when the game is redirected to one (PS3_NET_REDIRECT)
 * it fetches that server's authority at start and overwrites one slot of the
 * table in guest memory with it. The program file on disk is not touched, and
 * without a redirect nothing happens.
 *
 * The authority comes from the server's HTTP port, the game's own port 5077,
 * as key=value lines (Legacy Connected: GET /legacyconnected/ca):
 *   country, state, city, organization, unit, common_name, exponent (hex),
 *   modulus (hex)
 * It is fetched in the clear from the same address the TLS connection goes
 * to, so it only makes the game accept the server it was pointed at; it does
 * not protect against someone in between.
 *
 * Addresses are those of the 1.01 program; the slot's current contents are
 * checked first and anything unexpected is left alone. */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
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

constexpr uint16_t kHttpPort    = 5077;   /* the game's own auxiliary HTTP port */
constexpr char     kCaRoute[]   = "/legacyconnected/ca";
constexpr int      kTimeoutMs   = 3000;   /* a server that is not running delays the start by this */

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

/* GET kCaRoute from ip:kHttpPort; the body of a 200 reply, or "" on any failure. */
std::string fetch_ca(const char* ip)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return "";
    std::string body;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(kHttpPort);
    if (s != INVALID_SOCKET && inet_pton(AF_INET, ip, &a.sin_addr) == 1) {
        /* connect with a timeout, then blocking reads with one */
        u_long nonblocking = 1;
        ioctlsocket(s, FIONBIO, &nonblocking);
        connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a);
        fd_set wr, ex;
        FD_ZERO(&wr); FD_SET(s, &wr);
        FD_ZERO(&ex); FD_SET(s, &ex);
        timeval tv{ kTimeoutMs / 1000, (kTimeoutMs % 1000) * 1000 };
        if (select(0, nullptr, &wr, &ex, &tv) > 0 && FD_ISSET(s, &wr)) {
            nonblocking = 0;
            ioctlsocket(s, FIONBIO, &nonblocking);
            const DWORD ms = kTimeoutMs;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
            const std::string req = std::string("GET ") + kCaRoute + " HTTP/1.0\r\nHost: " + ip + "\r\n\r\n";
            if (send(s, req.data(), static_cast<int>(req.size()), 0) == static_cast<int>(req.size())) {
                std::string resp;
                char buf[4096];
                int n;
                while (resp.size() < 65536 && (n = recv(s, buf, sizeof buf, 0)) > 0) resp.append(buf, n);
                const size_t line = resp.find("\r\n"), head = resp.find("\r\n\r\n");
                if (resp.compare(0, 5, "HTTP/") == 0 && head != std::string::npos &&
                    resp.find(" 200") < line)
                    body = resp.substr(head + 4);
            }
        }
    }
    if (s != INVALID_SOCKET) closesocket(s);
    WSACleanup();
    return body;
}

}  // namespace

extern "C" void nhl_online_boot(void)
{
    const char* ip = getenv("PS3_NET_REDIRECT");
    if (!ip || !*ip) return;

    const std::string text = fetch_ca(ip);
    if (text.empty()) {
        printf("[online] no certificate authority from %s:%u%s (server not running?): "
               "online play will fail until the game is restarted with the server up\n",
               ip, kHttpPort, kCaRoute);
        return;
    }
    std::istringstream in(text);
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
        printf("[online] certificate authority from %s rejected (need a %u-bit modulus, an exponent "
               "and a common_name)\n", ip, kModSize * 8);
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
    printf("[online] trusting \"%s\" from %s\n", kv["common_name"].c_str(), ip);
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
extern "C" int nhl_t32_on;   /* nhl_t32.cpp */
extern "C" int nhl_online_skip_roster_check(uint32_t team)
{
    if (vm_base[0x0240BD24] == 0) return 0;   /* offline league: the stock path */
    /* [NHL-LC] the all-star teams follow the league teams: 60 / 61, with 32 teams 64 / 65 */
    const uint32_t first = nhl_t32_on ? 64 : 60;
    if (team != first && team != first + 1) return 0;
    fprintf(stderr, "[online] all-star team %u: organisation roster check skipped\n", team);
    fflush(stderr);
    return 1;
}

/* [NHL-LC] The roster check before an online game.
 *
 * func_00F1C448 compares the version of the loaded roster with the one the
 * server names and offers EA's roster download when they differ. One version
 * for a whole server cannot fit players with different rosters (30 and 32
 * teams), and whoever runs the server had to read it from a game log. The
 * game has a switch for the check, the tweak gEnableRosterDownload (object
 * 0x02329304, its value the byte at +0x1D): off, the check passes. Two
 * players still need the same roster: the matchmaking request carries its
 * version as an exact-match rule, which the server pairs by. The switch gets
 * its default (on) while the game starts, so it is turned off at the check
 * itself. Hook: tools/nhl_hooks.py ROSTER-CHECK-OFF at the entry of
 * func_00F1C448. */
extern "C" void nhl_online_roster_check_off(void)
{
    vm_base[0x02329304 + 0x1D] = 0;
}

/* [NHL-LC] GM Connected, creating a league with 32 teams.
 * func_00E8E1F0 builds the id list of the template's team/info request
 * (0, 2..29, 1, then the farm ids) and the team selection from the list's
 * first entries, in list order; stock that is the 30 NHL teams by city with
 * Winnipeg (slot 1) last. The hook (tools/nhl_hooks.py GMC-TEAMSELECT) makes
 * the list 64 ids long and the selection 32 teams; here the first 32 entries
 * get the selection order: the stock order with Seattle (30) after San Jose
 * (25) and Vegas (31) after Vancouver (28). `list` is the guest address of
 * the vector's first element. */
extern "C" void nhl_gmc_team_order(uint32_t list)
{
    if (!nhl_t32_on || list == 0) return;
    static const uint8_t order[32] = {
        0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 30,
        26, 27, 28, 31, 29, 1,
    };
    for (uint32_t i = 0; i < 32; i++) vm_write32(list + 4 * i, order[i]);
    fprintf(stderr, "[online] league creation: 32 teams in selection order written at %08X\n", list);
    fflush(stderr);
}

/* [NHL-LC] GM Connected, team selection of a new league: the panel pages
 * through panel+0x88 entries, a count it takes from the game's own database
 * (30 NHL teams), while the entries come from the list it has just fetched
 * (panel+0x7C -> vector begin / end, records of 0x94 bytes, built by
 * func_00E8E1F0). With 32 teams the last two entries could not be reached.
 * The count follows the list. Hook: tools/nhl_hooks.py GMC-SELECTCOUNT. */
extern "C" void nhl_gmc_select_count(uint32_t panel)
{
    const uint32_t list = vm_read32(panel + 0x7C);
    if (list == 0) return;
    const uint32_t begin = vm_read32(list), end = vm_read32(list + 4);
    if (begin == 0 || end <= begin) return;
    const uint32_t n = (end - begin) / 0x94;
    if (n == 0 || n > 64) return;
    const uint32_t before = vm_read32(panel + 0x88);
    vm_write32(panel + 0x88, n);
    fprintf(stderr, "[online] team selection: %u entries in the list, the panel counted %u\n", n, before);
    fflush(stderr);
}

/* [NHL-GMC32] func_0028B9D0 (tools/nhl_hooks.py, ADVANCE-NO-TEAM-GAME): a game of the period advance whose team
 * ids are negative is not simulated. */
extern "C" void nhl_gmc_no_team_game(int home, int away)
{
    fprintf(stderr, "[online] period advance: game of the teams %d and %d left out (no such teams)\n", home, away);
    fflush(stderr);
}
