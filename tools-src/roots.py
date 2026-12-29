"""Makes os/core/roots.bin, the authorities a secure connection may lead back to, from a list like the one that
comes with Git: python -I tools-src/roots.py ca-bundle.crt

For each: the length of its name, the bytes of its key (32, 48: x and y follow; 256 to 512: an RSA modulus), name, key."""
import base64, os, re, struct, sys


def tlv(b, i):
    n, j = b[i + 1], i + 2
    if n > 127:
        k = n & 127
        n, j = int.from_bytes(b[j:j + k], "big"), j + k
    return j, j + n


out, count = b"", 0
for pem in re.findall(r"-----BEGIN CERTIFICATE-----(.*?)-----END", open(sys.argv[1], encoding="utf-8", errors="replace").read(), re.S):
    d = base64.b64decode(pem)
    i, _ = tlv(d, tlv(d, 0)[0])
    parts = []
    if d[i] != 0xA0:
        continue  # version 1
    for _ in range(7):
        a, end = tlv(d, i)
        parts.append((i, a, end))
        i = end
    name, key = d[parts[5][0]:parts[5][2]], d[parts[6][0]:parts[6][2]]
    if bytes.fromhex("2a8648ce3d030107") in key:
        size, raw = 32, key[-64:]
    elif bytes.fromhex("2b81040022") in key:
        size, raw = 48, key[-96:]
    elif bytes.fromhex("2a864886f70d010101") in key:
        a, _ = tlv(key, 0)
        _, a = tlv(key, a)  # past the algorithm
        a, _ = tlv(key, a)
        a, _ = tlv(key, a + 1)
        a, end = tlv(key, a)
        raw = key[a:end].lstrip(b"\0")
        b, e = tlv(key, end)
        size = len(raw)
        if key[b:e] != b"\1\0\1" or size not in (256, 384, 512):
            continue
    else:
        continue
    out += struct.pack("<HH", len(name), size) + name + raw
    count += 1
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "os", "core", "roots.bin"), "wb") as f:
    f.write(out + b"\0\0\0\0")
print(count, "authorities,", len(out), "bytes")
