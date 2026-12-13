#!/usr/bin/env python3
"""The vita port's compiled shaders as one checksummed file (src/Port/Vita/ShaderPack.cpp reads it).

  shader_pack.py pack <ShaderCache dir> <shaders.pak>     every v2/v/**.gxp and v2/f/**.gxp, named by source hash
  shader_pack.py export <shaders.bin> <ShaderCache dir>   the shaders a device compiled, written back as .gxp files
"""
import os
import re
import struct
import sys

MAGIC = 0x31504853
M64 = (1 << 64) - 1
P32_1, P32_2, P32_3 = 0x9E3779B1, 0x85EBCA77, 0xC2B2AE3D
P64_1, P64_2, P64_3, P64_4, P64_5 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9, 0x85EBCA77C2B2AE63, 0x27D4EB2F165667C5


def secret():
    source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/Port/Vita/ShaderPack.cpp")).read()
    table = source[source.index("Secret[192] = {"):]
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})\b", table[:table.index("};")]))


SECRET = secret()
KEYS = [struct.unpack_from("<8Q", SECRET, s * 8) for s in range(16)]
LAST_KEY = struct.unpack_from("<8Q", SECRET, 192 - 64 - 7)
SCRAMBLE = struct.unpack_from("<8Q", SECRET, 128)


def accumulate(acc, data, at, key):
    values = struct.unpack_from("<8Q", data, at)
    for i in range(8):
        mixed = values[i] ^ key[i]
        acc[i ^ 1] += values[i]
        acc[i] += (mixed & 0xffffffff) * (mixed >> 32)


def xxh3(data):
    """XXH3_64bits for more than 240 bytes"""
    acc = [P32_3, P64_1, P64_2, P64_3, P64_4, P32_2, P64_5, P32_1]
    size = len(data)
    blocks = (size - 1) // 1024
    for b in range(blocks):
        for s in range(16):
            accumulate(acc, data, b * 1024 + s * 64, KEYS[s])
        for i in range(8):
            a = acc[i] & M64
            acc[i] = ((a ^ (a >> 47) ^ SCRAMBLE[i]) * P32_1) & M64
    for s in range((size - 1 - blocks * 1024) // 64):
        accumulate(acc, data, blocks * 1024 + s * 64, KEYS[s])
    accumulate(acc, data, size - 64, LAST_KEY)
    merge = struct.unpack_from("<8Q", SECRET, 11)
    result = size * P64_1
    for i in range(4):
        product = ((acc[i * 2] & M64) ^ merge[i * 2]) * ((acc[i * 2 + 1] & M64) ^ merge[i * 2 + 1])
        result += (product & M64) ^ (product >> 64)
    result &= M64
    result ^= result >> 37
    result = (result * 0x165667919E3779F9) & M64
    return result ^ (result >> 32)


def checksum(data):
    if len(data) > 240:
        return xxh3(data)
    return (xxh3(data + bytes(256 - len(data))) + len(data)) & M64


def pack(root, out):
    count = 0
    with open(out + ".tmp", "wb") as f:
        for fragment, stage in enumerate(("v", "f")):
            for folder, dirs, names in sorted(os.walk(os.path.join(root, "v2", stage))):
                for name in sorted(names):
                    if not name.endswith(".gxp"):
                        continue
                    data = open(os.path.join(folder, name), "rb").read()
                    if not data:
                        continue
                    f.write(struct.pack("<IIQQII", MAGIC, fragment, int(name[:-4], 16), checksum(data), len(data), 0) + data)
                    count += 1
    os.replace(out + ".tmp", out)
    print("%d shaders packed into %s, %d bytes" % (count, out, os.path.getsize(out)))


def export(source, root):
    data = open(source, "rb").read()
    at = count = 0
    while at + 32 <= len(data):
        magic, fragment, name, total, size, _ = struct.unpack_from("<IIQQII", data, at)
        body = data[at + 32:at + 32 + size]
        if magic != MAGIC or fragment > 1 or len(body) != size:
            break
        at += 32 + size
        if checksum(body) != total:
            continue
        folder = os.path.join(root, "v2", "vf"[fragment], "%02X" % (name >> 56))
        os.makedirs(folder, exist_ok=True)
        open(os.path.join(folder, "%X.gxp" % name), "wb").write(body)
        count += 1
    print("%d shaders written to %s" % (count, root))


if len(sys.argv) == 4 and sys.argv[1] == "pack":
    pack(sys.argv[2], sys.argv[3])
elif len(sys.argv) == 4 and sys.argv[1] == "export":
    export(sys.argv[2], sys.argv[3])
elif __name__ == "__main__":
    sys.exit(__doc__)
