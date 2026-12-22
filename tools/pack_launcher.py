"""Builds the one file a player downloads: the launcher with the program files behind it.

    python tools/pack_launcher.py <launcher.exe> <program folder> <out.exe>

The program folder is a working install (NHLLegacy.exe and what it needs); only the
program's own files are taken, never game data. Layout: launcher, zip, "LCPACK01", length
of the zip (8 bytes, little endian). nhl/launcher/app/package.cpp reads it and has the
same list of files.
"""
import os
import shutil
import struct
import sys
import zipfile

FILES = ["NHLLegacy.exe", "NHLLauncher.exe", "lcconnect.exe", "SDL3.dll",
         "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll", "README.txt"]
DIRS = ["ffmpeg", "licenses", "tools/ealayer3"]


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    launcher, program, out = sys.argv[1:]
    tmp = out + ".tmp"
    with open(tmp, "w+b") as f:
        with open(launcher, "rb") as l:
            shutil.copyfileobj(l, f)
        start = f.tell()
        # The offsets inside the zip count from its own first byte.
        with zipfile.ZipFile(Behind(f, start), "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for name in FILES:
                z.write(os.path.join(program, name), name)
            for d in DIRS:
                for base, _, names in os.walk(os.path.join(program, d)):
                    for n in sorted(names):
                        p = os.path.join(base, n)
                        z.write(p, os.path.relpath(p, program).replace(os.sep, "/"))
        f.seek(0, os.SEEK_END)
        size = f.tell() - start
        f.write(b"LCPACK01" + struct.pack("<Q", size))
    os.replace(tmp, out)
    print(f"{out}: {os.path.getsize(out) / 1e6:.0f} MB")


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


if __name__ == "__main__":
    main()
