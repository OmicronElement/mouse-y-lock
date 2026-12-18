"""Rename TinyCC stdcall exports to the undecorated names Shadows.exe imports."""
import struct
import sys

RENAMES = {
    "_DirectInputCreateA@16": "DirectInputCreateA",
    "_DirectInputCreateW@16": "DirectInputCreateW",
    "_DirectInputCreateEx@20": "DirectInputCreateEx",
    "_DllCanUnloadNow@0": "DllCanUnloadNow",
    "_DllGetClassObject@12": "DllGetClassObject",
    "_DllRegisterServer@0": "DllRegisterServer",
    "_DllUnregisterServer@0": "DllUnregisterServer",
    "_YLock_SelfTest@0": "YLock_SelfTest",
}


def rva_to_off(sections, rva):
    for va, span, raw in sections:
        if va <= rva < va + span:
            return raw + (rva - va)
    raise SystemExit(f"unmapped rva {rva:#x}")


def main():
    path = sys.argv[1]
    data = bytearray(open(path, "rb").read())
    e = struct.unpack_from("<I", data, 0x3C)[0]
    optsize = struct.unpack_from("<H", data, e + 20)[0]
    nsections = struct.unpack_from("<H", data, e + 6)[0]
    exp_rva, exp_size = struct.unpack_from("<II", data, e + 24 + 96)
    if exp_rva == 0:
        raise SystemExit("no export directory")
    sections = []
    sec_off = e + 24 + optsize
    for i in range(nsections):
        _name, vsize, va, rawsize, rawptr = struct.unpack_from("<8sIIII", data, sec_off + i * 40)
        sections.append((va, max(vsize, rawsize, 1), rawptr))
    o = rva_to_off(sections, exp_rva)
    nnames = struct.unpack_from("<I", data, o + 24)[0]
    names_rva = struct.unpack_from("<I", data, o + 32)[0]
    names = rva_to_off(sections, names_rva)
    seen = set()
    for i in range(nnames):
        nrva = struct.unpack_from("<I", data, names + i * 4)[0]
        no = rva_to_off(sections, nrva)
        end = data.find(b"\0", no)
        name = data[no:end].decode("ascii")
        new = RENAMES.get(name)
        if not new:
            print(f"keep {name}")
            continue
        if len(new) >= len(name):
            raise SystemExit(f"{new} does not fit in {name}")
        encoded = new.encode("ascii") + b"\0"
        data[no : no + len(encoded)] = encoded
        seen.add(name)
        print(f"{name} -> {new}")
    missing = set(RENAMES) - seen
    if missing:
        raise SystemExit(f"missing exports: {sorted(missing)}")
    open(path, "wb").write(data)


if __name__ == "__main__":
    main()
