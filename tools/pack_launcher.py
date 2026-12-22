"""Packs the one file a player downloads: the launcher with the program files behind it.
tools/build_launcher.py calls it.

The program folder holds NHLLegacy.exe and what it needs; only the program's own files are
taken, never game data. Layout: launcher, zip, "LCPACK01", length of the zip (8 bytes, little
endian). nhl/launcher/app/package.cpp reads it and has the same list of files.

version.txt in the zip names the build: the version is for people, the id stands for the
content, and a launcher updates itself when its server has another id.
"""
import hashlib
import os
import shutil
import struct
import zipfile

FILES = ["NHLLegacy.exe", "NHLLauncher.exe", "lcconnect.exe", "SDL3.dll",
         "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll", "README.txt", "whats_new.txt", "shaders.bin"]
DIRS = ["ffmpeg", "licenses", "tools/ealayer3"]


def program_files(program):
    """(name in the zip, path) of every program file, always in the same order."""
    out = [(n, os.path.join(program, n)) for n in FILES]
    for d in DIRS:
        for base, dirs, names in os.walk(os.path.join(program, d)):
            dirs.sort()
            for n in sorted(names):
                p = os.path.join(base, n)
                out.append((os.path.relpath(p, program).replace(os.sep, "/"), p))
    return out


def pack(launcher, program, out, version):
    """Writes the file and returns the build's id."""
    files = program_files(program)
    sums = hashlib.sha256()
    for name, path in [("Launcher.exe", launcher)] + files:
        with open(path, "rb") as f:
            sums.update(f"{name} {hashlib.file_digest(f, 'sha256').hexdigest()}\n".encode())
    build = sums.hexdigest()[:16]
    tmp = out + ".tmp"
    with open(tmp, "w+b") as f:
        with open(launcher, "rb") as l:
            shutil.copyfileobj(l, f)
        start = f.tell()
        # The offsets inside the zip count from its own first byte.
        with zipfile.ZipFile(Behind(f, start), "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for name, path in files:
                z.write(path, name)
            z.writestr("version.txt", f"version = {version}\nid = {build}\n")
        f.seek(0, os.SEEK_END)
        size = f.tell() - start
        f.write(b"LCPACK01" + struct.pack("<Q", size))
    os.replace(tmp, out)
    return build


class Behind:
    """The part of a file from a position on, as a file of its own."""

    def __init__(self, f, start):
        self.f, self.start = f, start

    def tell(self):
        return self.f.tell() - self.start

    def seek(self, n, whence=os.SEEK_SET):
        return self.f.seek(n + self.start if whence == os.SEEK_SET else n, whence) - self.start

    def seekable(self):
        return True

    def __getattr__(self, name):
        return getattr(self.f, name)
