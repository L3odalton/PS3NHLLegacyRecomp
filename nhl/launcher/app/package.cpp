#include "package.h"

#include <cstring>
#include <fstream>
#include <memory>

#include "miniz.h"
#include "plat.h"

namespace package {
namespace {
constexpr char kMark[] = "LCPACK01";
constexpr const char* kList = "program_files.txt";
// What belongs to the program when it lies in a folder (and what goes into the package).
const char* const kFiles[] = { "NHLLegacy.exe", "NHLLauncher.exe", "lcconnect.exe", "SDL3.dll", "msvcp140.dll",
                               "vcruntime140.dll", "vcruntime140_1.dll", "README.txt" };
const char* const kDirs[] = { "ffmpeg", "licenses", "tools/ealayer3" };

struct Part { std::string name; uint64_t size; };

// A name from the package or the list, made safe: relative, and nowhere out of the folder.
bool safe(const std::string& name)
{
    const fs::path p = plat::from_utf8(name);
    if (name.empty() || p.is_absolute() || p.has_root_name() || p.has_root_directory()) return false;
    for (const fs::path& s : p) if (s == "..") return false;
    return true;
}

using Read = std::function<size_t(char*, size_t)>;
std::string write_file(const fs::path& to, uint64_t size, const Read& read, const std::function<bool(uint64_t)>& step)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::path tmp = to;
    tmp += ".new";
    {
        std::ofstream o(tmp, std::ios::binary);
        if (!o) return "Cannot write " + plat::utf8(to) + ".";
        std::vector<char> buf(1 << 20);
        for (uint64_t done = 0; done < size;) {
            const size_t n = read(buf.data(), (size_t)std::min<uint64_t>(buf.size(), size - done));
            if (!n) { o.close(); fs::remove(tmp, ec); return "The download is damaged. Download it again."; }
            o.write(buf.data(), (std::streamsize)n);
            done += n;
            if (!step(n)) { o.close(); fs::remove(tmp, ec); return "cancelled"; }
        }
        o.close();
        if (!o) { fs::remove(tmp, ec); return "Cannot write " + plat::utf8(to) + "."; }
    }
    fs::rename(tmp, to, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return plat::utf8(to.filename()) + " is in use. Close the game and try again.";
    }
    return "";
}
}  // namespace

uint64_t folder_size(const fs::path& dir)
{
    std::error_code ec;
    uint64_t n = 0;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) n += it->file_size(e2);
    }
    return n;
}

Source find(const fs::path& exe, const fs::path& folder)
{
    Source s;
    s.exe = exe;
    std::error_code ec;
    s.exe_size = fs::file_size(exe, ec);
    std::ifstream f(exe, std::ios::binary);
    char tail[16] = {};
    if (f && s.exe_size > 16 && f.seekg((std::streamoff)s.exe_size - 16) && f.read(tail, 16) && !memcmp(tail, kMark, 8)) {
        uint64_t n = 0;
        for (int i = 7; i >= 0; i--) n = n << 8 | (uint8_t)tail[8 + i];
        if (n && n < s.exe_size - 16) { s.zip_size = n; s.exe_size -= 16 + n; }
    }
    const fs::path d = folder.empty() ? exe.parent_path() : folder;
    if (!s.zip_size && fs::exists(d / "NHLLegacy.exe", ec)) s.folder = d;
    return s;
}

std::string install(const Source& s, const fs::path& dir, std::atomic<double>& frac, const std::atomic<bool>& cancel)
{
    if (!s.ok()) return "This download is not complete. Download it again.";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!s.folder.empty() && fs::equivalent(s.folder, dir, ec)) return "";   // started from the installed folder

    std::vector<Part> parts;
    mz_zip_archive zip = {};
    FILE* zf = nullptr;
    struct Close { mz_zip_archive& z; FILE*& f; ~Close() { if (f) { mz_zip_reader_end(&z); fclose(f); } } } close{ zip, zf };
    if (s.zip_size) {
#ifdef _WIN32
        zf = _wfopen(s.exe.c_str(), L"rb");
        if (zf) _fseeki64(zf, (long long)s.exe_size, SEEK_SET);
#else
        zf = fopen(s.exe.c_str(), "rb");
        if (zf) fseeko(zf, (off_t)s.exe_size, SEEK_SET);
#endif
        if (!zf || !mz_zip_reader_init_cfile(&zip, zf, s.zip_size, 0)) return "The download is damaged. Download it again.";
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&zip, i, &st) || !safe(st.m_filename)) return "The download is damaged. Download it again.";
            parts.push_back({ st.m_filename, st.m_uncomp_size });
        }
    } else {
        for (const char* n : kFiles)
            if (fs::is_regular_file(s.folder / n, ec)) parts.push_back({ n, fs::file_size(s.folder / n, ec) });
        for (const char* d : kDirs)
            for (auto it = fs::recursive_directory_iterator(s.folder / d, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
                if (it->is_regular_file()) parts.push_back({ plat::utf8(it->path().lexically_relative(s.folder)), it->file_size() });
    }

    uint64_t total = s.exe_size, done = 0;
    for (const Part& p : parts) total += p.size;
    auto step = [&](uint64_t n) { done += n; frac = (double)done / (double)total; return !cancel; };

    // The list first: a cancelled install can then be removed as well.
    std::string list = std::string(kLauncher) + "\n";
    for (const Part& p : parts) if (p.name.back() != '/') list += p.name + "\n";
    size_t at = 0;
    if (std::string e = write_file(dir / kList, list.size(), [&](char* b, size_t n) { memcpy(b, list.data() + at, n); at += n; return n; },
                                   [&](uint64_t) { return true; }); !e.empty()) return e;

    for (size_t i = 0; i < parts.size(); i++) {
        const Part& p = parts[i];
        if (p.name.back() == '/') continue;
        std::string e;
        if (s.zip_size) {
            mz_zip_reader_extract_iter_state* it = mz_zip_reader_extract_iter_new(&zip, (mz_uint)i, 0);
            if (!it) return "The download is damaged. Download it again.";
            e = write_file(dir / plat::from_utf8(p.name), p.size, [&](char* b, size_t n) { return mz_zip_reader_extract_iter_read(it, b, n); }, step);
            if (!mz_zip_reader_extract_iter_free(it) && e.empty()) e = "The download is damaged. Download it again.";   // the checksum
        } else {
            std::ifstream f(s.folder / plat::from_utf8(p.name), std::ios::binary);
            e = write_file(dir / plat::from_utf8(p.name), p.size, [&](char* b, size_t n) { f.read(b, (std::streamsize)n); return (size_t)f.gcount(); }, step);
        }
        if (!e.empty()) return e;
    }
    if (!fs::equivalent(s.exe, dir / kLauncher, ec)) {
        std::ifstream f(s.exe, std::ios::binary);
        if (std::string e = write_file(dir / kLauncher, s.exe_size, [&](char* b, size_t n) { f.read(b, (std::streamsize)n); return (size_t)f.gcount(); }, step); !e.empty())
            return e;
    }
    frac = 1;
    return "";
}

std::string uninstall(const fs::path& dir, bool keep)
{
    std::error_code ec;
    if (!fs::exists(dir / kList, ec)) return "NHL Legacy is not installed here.";
    std::vector<fs::path> files;
    {
        std::ifstream f(dir / kList, std::ios::binary);
        for (std::string l; std::getline(f, l);) {
            if (!l.empty() && l.back() == '\r') l.pop_back();
            if (safe(l)) files.push_back(plat::from_utf8(l));
        }
    }
    // The program first: while the game runs its exe cannot go, and then nothing else should.
    for (const fs::path& f : files) {
        fs::remove(dir / f, ec);
        if (ec) return plat::utf8(f.filename()) + " is in use. Close the game and try again.";
    }
    std::vector<const char*> dirs = { "data", "game", "logs" };
    if (!keep) for (const char* d : { "user", "mods", "music" }) dirs.push_back(d);
    std::string err;
    for (const char* d : dirs) {
        fs::remove_all(dir / d, ec);
        if (ec) err = "Some files in " + plat::utf8(dir / d) + " could not be removed.";
    }
    if (!keep) fs::remove(dir / "nhl_settings.ini", ec);
    for (const fs::path& f : files)
        for (fs::path p = f.parent_path(); !p.empty(); p = p.parent_path()) fs::remove(dir / p, ec);   // only when empty
    fs::remove(dir / kList, ec);
    fs::remove(dir, ec);
    return err;
}
}  // namespace package
