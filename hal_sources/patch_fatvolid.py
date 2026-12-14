#!/usr/bin/env python3
"""
patch_fatvolid_v4.py  IN_libandroid_runtime.so  OUT_libandroid_runtime.so

Makes android.os.FileUtils.getFatVolumeId() (native, in libandroid_runtime.so) return 127 instead of -1,
so MediaProvider works with an ext4 /sdcard.

The function is found through the JNI registration table of android.os.FileUtils:
    { "setPermissions", "(Ljava/lang/String;III)I", fn }, { "getPermissions", "(Ljava/lang/String;[I)I", fn },
    { "getFatVolumeId", "(Ljava/lang/String;)I", fn }
Strategy A: entry whose name pointer points at "getFatVolumeId" and whose signature is "(Ljava/lang/String;)I".
Strategy B: no name needed - entry that follows the setPermissions / getPermissions entries (their signatures are unique).
Prelinked libraries (Gingerbread "PRE " trailer) store pointers as prelink_base + vaddr: this is handled.
If both fail, a diagnostic dump is printed and NOTHING is written. Pure Python, input is never modified.
"""
import struct, sys
from collections import Counter

RETVAL = 127
SIG_GET = b"(Ljava/lang/String;)I\x00"
SIG_SET = b"(Ljava/lang/String;III)I\x00"
SIG_PERM = b"(Ljava/lang/String;[I)I\x00"
NAME = b"getFatVolumeId\x00"

def main():
    if len(sys.argv) != 3:
        print(__doc__); sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    data = bytearray(open(src, "rb").read())
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        sys.exit("not a 32-bit little-endian ELF")
    u32 = lambda o: struct.unpack_from("<I", data, o)[0]

    e_phoff = u32(0x1C)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x2A)
    loads, dyn = [], None
    for i in range(e_phnum):
        p_type, p_off, p_va, _pa, p_fs, _ms, _fl, _al = struct.unpack_from("<8I", data, e_phoff + i * e_phentsize)
        if p_type == 1: loads.append((p_off, p_va, p_fs))
        if p_type == 2: dyn = (p_off, p_fs)

    def off2va(off):
        for po, pv, pf in loads:
            if po <= off < po + pf: return pv + off - po
    def va2off(va):
        for po, pv, pf in loads:
            if pv <= va < pv + pf: return po + va - pv
    def cstr(va, n=48):
        o = va2off(va)
        return bytes(data[o:o + n]).split(b"\x00")[0] if o is not None else b"?"
    def find_all(pat):
        res, s = [], 0
        while True:
            i = data.find(pat, s)
            if i < 0: return res
            res.append(i); s = i + 1
    def words_equal(va):
        return [o for o in find_all(struct.pack("<I", va)) if o % 4 == 0]

    prelink_base = u32(len(data) - 8) if data[-4:] == b"PRE " else 0
    bases = [prelink_base] + ([0] if prelink_base else [])
    print("prelink base: 0x%x%s" % (prelink_base, "" if prelink_base else " (not prelinked)"))

    sig_get_vas = [off2va(i) for i in find_all(SIG_GET)]
    sig_set_vas = [off2va(i) for i in find_all(SIG_SET)]
    sig_perm_vas = [off2va(i) for i in find_all(SIG_PERM)]
    name_vas = [off2va(i) for i in find_all(NAME)]          # also matches when it is the tail of a longer string

    candidates = []   # (strategy, base, file offset) of {name, sig, fn} entries for getFatVolumeId
    for base in bases:
        # Strategy A: name pointer + signature
        for nva in name_vas:
            for o in words_equal(nva + base):
                if o + 12 <= len(data) and (u32(o + 4) - base) in sig_get_vas:
                    candidates.append(("A", base, o))
        # Strategy B: neighbours (entry size is 12 bytes): set, perm, get
        for sva in sig_set_vas:
            for o in words_equal(sva + base):
                if o + 28 <= len(data) and (u32(o + 12) - base) in sig_perm_vas and (u32(o + 24) - base) in sig_get_vas:
                    candidates.append(("B", base, o + 20))

    uniq = sorted({(b, o) for _, b, o in candidates})
    if len(uniq) == 1:
        base, o = uniq[0]
        name_p, sig_p, fn_p = struct.unpack_from("<III", data, o)
        name_va, sig_va, fn = name_p - base, sig_p - base, fn_p - base
        print("JNI entry found at file offset 0x%x (strategy %s, base 0x%x): name=%r sig=%r fn=0x%08x" % (
            o, "+".join(sorted({k for k, b, v in candidates if v == o})), base, cstr(name_va), cstr(sig_va), fn))
        thumb = fn & 1
        foff = va2off(fn & ~1)
        if foff is None:
            sys.exit("function pointer 0x%08x is not inside a loadable segment - not patching" % fn)
        print("function is %s, file offset 0x%x" % ("Thumb" if thumb else "ARM", foff))
        print("original bytes:", bytes(data[foff:foff + 16]).hex(" "))
        patch = struct.pack("<HH", 0x2000 | RETVAL, 0x4770) if thumb else struct.pack("<II", 0xE3A00000 | RETVAL, 0xE12FFF1E)
        data[foff:foff + len(patch)] = patch
        print("patched bytes :", bytes(data[foff:foff + 16]).hex(" "))
        open(dst, "wb").write(data)
        print("written:", dst)
        return

    # ---------------- diagnostics ----------------
    print("could not locate the entry uniquely (candidates: %r)" % candidates)
    print("ELF e_type=%d e_machine=%d; PT_LOAD:" % struct.unpack_from("<HH", data, 0x10))
    for po, pv, pf in loads: print("   off=0x%x vaddr=0x%x filesz=0x%x" % (po, pv, pf))
    print("tried prelink bases:", ["0x%x" % b for b in bases])
    for label, vas in (("name getFatVolumeId", name_vas), ("sig (String)I", sig_get_vas),
                       ("sig (String;III)I", sig_set_vas), ("sig (String;[I)I", sig_perm_vas)):
        print("%s: vaddrs %s" % (label, ["0x%x" % v for v in vas]))
        for va in vas:
            for base in bases:
                ws = words_equal(va + base)
                print("   words equal to 0x%x (base 0x%x): %s" % (va + base, base, ["0x%x" % w for w in ws][:12] if ws else "NONE"))
    # relocation table overview
    if dyn:
        d_off, d_sz = dyn
        tags = {}
        for k in range(0, d_sz, 8):
            t, v = struct.unpack_from("<II", data, d_off + k)
            if t == 0: break
            tags[t] = v
        print("dynamic tags present:", sorted(tags))
        if 17 in tags and 18 in tags:        # DT_REL, DT_RELSZ
            ro = va2off(tags[17]); n = tags[18] // 8
            types = Counter(struct.unpack_from("<I", data, ro + 8 * i + 4)[0] & 0xff for i in range(n))
            print("DT_REL entries: %d, types: %s" % (n, dict(types)))
            sample = [(struct.unpack_from("<II", data, ro + 8 * i)) for i in range(min(n, 3))]
            for r_off, r_info in sample:
                po = va2off(r_off)
                print("   sample reloc r_offset=0x%x type=%d in-place value=%s" % (r_off, r_info & 0xff, hex(u32(po)) if po is not None else "?"))
        if 1 in tags: pass
    sys.exit("nothing was written")

if __name__ == "__main__":
    main()
