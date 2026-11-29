# Find every copy of EA's chunked DMA transfer helper in the lifted SPU images.
# usage: dmahelper_scan.py <eboot.elf> <port spu dir>  -> prints "<kind> <body EA> <cond-chunk function address>"
import os, re, struct, sys
b = open(sys.argv[1], 'rb').read()
W = '0400030C ???????? 0400038B 3FE00189 04000208 409FFF8E 32001100 4080009E 4080011F ???????? 7C00021B 21A00803 8347CF06 3FE0040F 5C01C29D 4080021C 5C03C299 7C000E97 82C68E1B 21A0088F 40800418 21A0090A 58038295 14FC0292 7C000C93 82858C17 7C000A86 82250913 40A00010 80E44806 08014385 3FBF0384 1801C489 21A00987 21A00A0C 21A00A8B 18410403 B040C18D 68010402 04000108 04000483 3FE1040A 5C00C284 5C004286 217FED85 35000000'.split()
pat = b''.join(b'....' if w[0] == '?' else re.escape(bytes.fromhex(w)) for w in W)
imgs = []
for d in os.listdir(sys.argv[2]):
    m = re.match(r'nhl_(prog|job)_([0-9A-F]{8})$', d)
    if m: imgs.append((int(m.group(2), 16), m.group(1)))
imgs.sort()
hits = []
for m in re.finditer(pat, b, re.S):
    if m.start() % 4: continue
    ea = m.start() + 0x10000
    body = max((e, k) for e, k in imgs if e <= ea)
    off = ea - body[0]
    cond = off + 0xA0 + (0x80 if body[1] == 'prog' else 0)
    hits.append((body[1], body[0], cond))
if __name__ == '__main__':
    for k, e, c in hits: print(k, '%08X' % e, '%X' % c)
    print('copies', len(hits), 'in images', len(set(e for _, e, _ in hits)), 'of', len(imgs))
