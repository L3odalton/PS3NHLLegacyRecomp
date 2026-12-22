"""Builds "NHL Legacy.exe", the one file the players of a server get.

    python tools/build_launcher.py [--server <folder>] [--update <file.pkg>] [--game <folder>] [--out <file.exe>]

--server  the source of Legacy Connected, which the connection helper is built from
--update  your copy of the official 1.01 update; without it it is loaded from Sony
--game    a game folder whose compiled shaders go into the file, besides the installed game's
--out     where the file goes (default: dist/NHL Legacy.exe)

What is already built stays: the first run takes about 20 to 40 minutes, the next ones as long
as what has changed. It needs Windows and the tools BUILDING.md lists. Upload the file on
the server under Admin, Game files; the launchers then update themselves.
"""
import argparse
import glob
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PS3 = os.path.join(ROOT, "ps3recomp", "ps3recomp-master")
EBOOT = os.path.join(ROOT, "bin", "EBOOT_v101.elf")
EBOOT_SHA256 = "2468698aca9c512c284384f2d8f5a78dd07599da37aafe3a24ef65c23b6e5179"
PORT = os.path.join(ROOT, "nhl", "port")
NEWS = os.path.join(ROOT, "nhl", "launcher", "app", "whats_new.txt")
STAMP = os.path.join(PORT, "recompiled", "lift.stamp")

# FFmpeg, the EALayer3 encoder, SDL3, Microsoft's runtime and the licences, as the port's
# author publishes them. Nothing else is taken from that file.
PARTS_ZIP = "NHL-Legacy-Native_v1.0.5.zip"
PARTS_URL = "https://github.com/csrpfivem/PS3NHLLegacyRecomp/releases/download/v1.0.5/" + PARTS_ZIP
PARTS_SHA256 = "cd4ecf3fff882df63704774b6132b136d1ab7160fd3e99f526e9a116a1b0dc32"
OURS = ("NHLLegacy.exe", "NHLLauncher.exe")

# What the lifted code is made from, besides the EBOOT. A change in the first group means a
# new lift; the hooks can also be put into the code that is there.
LIFT_INPUTS = ["tools/nhl_restore_preamble.py", "tools/nhl_ppu_flags.py", "tools/nhl_t32_lift.py",
               "tools/nhl_t32_extract.py", "tools/nhl_t32_bagm.py", "tools/nhl_spu_lift.py",
               "tools/nhl_spu_dual.py", "nhl/t32/t32_patch.json", "nhl/port/handwritten/*",
               "ps3recomp/ps3recomp-master/tools/*.py"]
HOOK_INPUTS = ["tools/nhl_hooks.py", "tools/nhl_hooks_data.py"]


def say(text):
    print(f"[{time.strftime('%H:%M:%S')}] {text}", flush=True)


def run(*cmd, cwd=ROOT, env=None):
    if subprocess.run(cmd, cwd=cwd, env=env).returncode:
        sys.exit("This step failed: " + " ".join(cmd))


def dev(*cmd):
    run("cmd", "/d", "/c", "tools\\devenv.cmd", *cmd)


def python(script, *args):
    run(sys.executable, "-I", script, *args)


def sha256(path):
    if not os.path.isfile(path):
        return ""
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def digest(patterns):
    h = hashlib.sha256()
    for pattern in patterns:
        for p in sorted(glob.glob(os.path.join(ROOT, pattern))):
            if os.path.isfile(p):
                with open(p, "rb") as f:
                    h.update(os.path.basename(p).encode() + f.read().replace(b"\r\n", b"\n"))
    return h.hexdigest()


def check_tools(server):
    missing = []
    if sys.version_info < (3, 11):
        missing.append("Python 3.11 or newer")
    with open(os.path.join(ROOT, "tools", "devenv.cmd")) as f:
        vcvars = f.read().split('call "', 1)[1].split('"', 1)[0]
    if not os.path.isfile(vcvars):
        missing.append('Visual Studio 2022 Build Tools with "Desktop development with C++"')
    if not glob.glob(os.path.join(ROOT, "toolchain", "clang+llvm-23.1.3-*", "bin", "clang-cl.exe")):
        missing.append("LLVM 23.1.3 for Windows, unpacked into toolchain\\ (clang+llvm-23.1.3-x86_64-pc-windows-msvc.tar.xz "
                       "from github.com/llvm/llvm-project/releases)")
    for tool, name in (("cmake", "CMake 3.24 or newer"), ("ninja", "Ninja"), ("go", "Go 1.27 or newer")):
        if not shutil.which(tool):
            missing.append(name)
    if not os.path.isdir(os.path.join(server, "cmd", "lcconnect")):
        missing.append("the source of Legacy Connected: name its folder with --server")
    if missing:
        sys.exit("Missing on this computer:\n  " + "\n  ".join(missing))


def build(source, folder, *targets, options=()):
    if not os.path.isfile(os.path.join(ROOT, folder, "build.ninja")):
        dev("cmake", "-S", source, "-B", folder, "-G", "Ninja", "-DCMAKE_C_COMPILER=clang-cl",
            "-DCMAKE_CXX_COMPILER=clang-cl", "-DCMAKE_BUILD_TYPE=Release", *options)
    dev("cmake", "--build", folder, "--target", *targets)


def get_eboot(update):
    if sha256(EBOOT) == EBOOT_SHA256:
        return
    os.makedirs(os.path.dirname(EBOOT), exist_ok=True)
    run(os.path.join(ROOT, "nhl", "build_app", "eboot.exe"), EBOOT, *([os.path.abspath(update)] if update else []))
    if sha256(EBOOT) != EBOOT_SHA256:
        sys.exit("The update's EBOOT is not the one of version 1.01.")


def lift():
    """The game's code as C and C++ (BUILDING.md, step 2)."""
    want = [digest(LIFT_INPUTS), digest(HOOK_INPUTS)]
    have = open(STAMP).read().split() if os.path.isfile(STAMP) else None
    if have == want:
        return
    if have is None and os.path.isfile(os.path.join(PORT, "nhl_t32_funcs.cpp")) \
            and subprocess.run([sys.executable, "-I", "tools/nhl_hooks.py", "--check"], cwd=ROOT, stdout=subprocess.DEVNULL).returncode == 0:
        pass        # lifted by hand, and complete
    elif have and have[0] == want[0]:
        say("Putting the changed hooks into the game's code")
        python("tools/nhl_hooks.py")
        python("tools/nhl_hooks.py", "--check")
    else:
        say("Translating the game's code, about 5 minutes")
        tools, out = os.path.join(PS3, "tools"), os.path.join(ROOT, "nhl", "out")
        if os.path.isfile(STAMP):
            os.remove(STAMP)
        run(sys.executable, os.path.join(tools, "ppu_loader.py"), EBOOT, "-o", out)
        run(sys.executable, os.path.join(tools, "ppu_lifter.py"), EBOOT, "--functions", os.path.join(out, "EBOOT_v101.functions.json"),
            "--hle-stubs", os.path.join(out, "EBOOT_v101.imports.json"), "--code-end", "0x1a62e4c", "--chunks", "256",
            "--output", os.path.join(PORT, "recompiled"))
        python("tools/nhl_restore_preamble.py")
        python("tools/nhl_ppu_flags.py", "nhl/port/recompiled/ppu_recomp_*.cpp")
        python("tools/nhl_t32_lift.py", "nhl/t32/t32_patch.json", "nhl/t32/baseline", "--baseline")
        python("tools/nhl_t32_lift.py", "nhl/t32/t32_patch.json", "nhl/t32/patched")
        python("tools/nhl_ppu_flags.py", "nhl/t32/baseline/recompiled/ppu_recomp_*.cpp")
        python("tools/nhl_ppu_flags.py", "nhl/t32/patched/recompiled/ppu_recomp_*.cpp")
        for script in ("nhl_t32_extract", "nhl_t32_bagm", "nhl_spu_lift", "nhl_hooks"):
            python(f"tools/{script}.py")
        python("tools/nhl_hooks.py", "--check")
    with open(STAMP, "w") as f:
        f.write("\n".join(want))


def get_parts(program):
    """The files that are not ours, once."""
    done = os.path.join(program, ".parts")
    if os.path.isfile(done) and open(done).read() == PARTS_SHA256:
        return
    file = os.path.join(ROOT, "toolchain", PARTS_ZIP)
    if sha256(file) != PARTS_SHA256:
        say("Loading FFmpeg and the other parts, 178 MB")
        with urllib.request.urlopen(PARTS_URL) as r, open(file + ".part", "wb") as f:
            shutil.copyfileobj(r, f, 1 << 20)
        if sha256(file + ".part") != PARTS_SHA256:
            sys.exit("The download is damaged. Try again.")
        os.replace(file + ".part", file)
    with zipfile.ZipFile(file) as z:
        for e in z.infolist():
            name = e.filename.split("/", 1)[-1]
            if e.is_dir() or not name or name in OURS or ".." in name:
                continue
            to = os.path.join(program, name)
            os.makedirs(os.path.dirname(to), exist_ok=True)
            with z.open(e) as r, open(to, "wb") as f:
                shutil.copyfileobj(r, f)
    with open(done, "w") as f:
        f.write(PARTS_SHA256)


def installed_game():
    """The folder the launcher has installed the game into on this computer."""
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Uninstall\NHL Legacy") as k:
            return [winreg.QueryValueEx(k, "InstallLocation")[0]]
    except OSError:
        return []


def read_shaders(path, into):
    """The whole records of a fxc_cache.bin (fxc_load in rsx_d3d12_backend.c), by their key."""
    if not os.path.isfile(path):
        return
    with open(path, "rb") as f:
        data = f.read()
    head, at = struct.Struct("<IIQQIII"), 0
    while at + head.size <= len(data):
        magic, kind, k1, k2, length, size, check = head.unpack_from(data, at)
        end = at + head.size + size
        if magic != 0x31435846 or not size or end > len(data):
            break
        h = 2166136261
        for b in data[at + head.size:end]:
            h = (h ^ b) * 16777619 & 0xFFFFFFFF
        if h != check:
            break
        into.setdefault((kind, k1, k2, length), data[at:end])
        at = end


def collect_shaders(program, games):
    """Every shader the game has compiled here goes along, so that the players' first match does
    not stop for them. They fit any graphics card. What was collected once stays."""
    file, found = os.path.join(program, "shaders.bin"), {}
    read_shaders(file, found)
    for g in games:
        read_shaders(os.path.join(g, "user", "shadercache", "fxc_cache.bin"), found)
    with open(file + ".part", "wb") as f:
        f.writelines(found.values())
    os.replace(file + ".part", file)
    say(f"{len(found)} compiled shaders go along")


def version():
    """The number at the top of whats_new.txt, which the launcher shows its player."""
    with open(NEWS, encoding="utf-8") as f:
        number = f.readline().split("|")[0].strip()
    if not number.isdigit():
        sys.exit(f"{NEWS} does not start with a version")
    return number


def main():
    beside = [p for p in (os.path.join(ROOT, "..", "..", "server"), os.path.join(ROOT, "..", "legacy-connected")) if os.path.isdir(p)]
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--server", default=beside[0] if beside else "")
    a.add_argument("--update")
    a.add_argument("--game", action="append", default=[])
    a.add_argument("--out", default=os.path.join(ROOT, "dist", "NHL Legacy.exe"))
    a = a.parse_args()
    check_tools(a.server)

    say("Building the launcher")
    build("nhl\\launcher\\app", "nhl\\build_app", "Launcher", "eboot")
    build("nhl\\launcher", "nhl\\build_launcher", "NHLLauncher")
    get_eboot(a.update)
    lift()
    say("Building the game, the first time about 15 to 30 minutes")
    build("nhl\\port", "nhl\\build", "NHLLegacy",
          options=(f"-DPS3RECOMP_DIR={PS3}", "-DNHL_PGO_USE=" + os.path.join(ROOT, "nhl", "pgo", "release296.profdata")))

    program = os.path.join(ROOT, "nhl", "build_dist")
    os.makedirs(program, exist_ok=True)
    say("Building the connection helper")
    run("go", "build", "-o", os.path.join(program, "lcconnect.exe"), "./cmd/lcconnect", cwd=os.path.abspath(a.server),
        env=os.environ | {"CGO_ENABLED": "0", "GOOS": "windows", "GOARCH": "amd64"})
    get_parts(program)
    shutil.copy2(NEWS, program)
    shutil.copy2(os.path.join(ROOT, "nhl", "build", "NHLLegacy.exe"), program)
    shutil.copy2(os.path.join(ROOT, "nhl", "build_launcher", "NHLLauncher.exe"), program)

    collect_shaders(program, a.game + installed_game())

    say("Packing")
    out = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    from pack_launcher import pack
    number = version()
    pack(os.path.join(ROOT, "nhl", "build_app", "Launcher.exe"), program, out, number)
    say(f"Done: {out}, version {number}, {os.path.getsize(out) / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
