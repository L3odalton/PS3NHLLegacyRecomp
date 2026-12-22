// eboot <out.elf> [update]: the decrypted EBOOT that the port is lifted from, out of the
// 1.01 update (a .pkg or a folder with USRDIR). Without one it is loaded from Sony, as the
// launcher does it for a player. Used by tools/build_launcher.py.
#include <cstdio>
#include <fstream>

#include "../installer.h"
#include "../pkg.h"
#include "../self_decrypt.h"
#include "plat.h"
#include "sony.h"

namespace fs = std::filesystem;

static std::string make(const fs::path& out, fs::path update)
{
    if (update.empty()) {
        printf("Loading the update 1.01 from Sony\n");
        update = out.parent_path() / "update_1.01.pkg";
        std::atomic<double> frac{ 0 };
        const std::atomic<bool> cancel{ false };
        if (std::string e = plat::download(kUpdateUrl, update, frac, cancel); !e.empty()) return e;
    }
    std::string info;
    if (std::string e = check_update_source(update.wstring(), &info); !e.empty()) return e;
    std::vector<uint8_t> self, elf;
    if (fs::is_directory(update)) {
        std::ifstream f(update / "USRDIR" / "EBOOT.BIN", std::ios::binary);
        self.assign(std::istreambuf_iterator<char>(f), {});
    } else {
        PkgFile pkg;
        if (!pkg.open(update.wstring())) return pkg.error();
        if (!pkg.verify_digest(nullptr)) return "The update is damaged.";
        const PkgEntry* e = pkg.find("USRDIR/EBOOT.BIN");
        if (!e || !pkg.read_all(*e, self)) return "The update has no EBOOT.BIN.";
    }
    if (std::string e = self_to_elf(self, elf); !e.empty()) return e;
    std::ofstream o(out, std::ios::binary);
    o.write((const char*)elf.data(), (std::streamsize)elf.size());
    o.close();
    return o ? "" : "Cannot write " + plat::utf8(out) + ".";
}

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::vector<std::string> a = plat::arguments();
    if (a.empty()) { printf("usage: eboot <out.elf> [update.pkg or folder]\n"); return 2; }
    const std::string e = make(plat::from_utf8(a[0]), a.size() > 1 ? plat::from_utf8(a[1]) : fs::path());
    if (!e.empty()) printf("%s\n", e.c_str());
    return e.empty() ? 0 : 1;
}
