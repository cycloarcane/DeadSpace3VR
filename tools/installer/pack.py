"""Append the payload to the installer stub. usage: pack.py <stub.exe> <out.exe> name=path ..."""
import struct, sys
stub, out, items = sys.argv[1], sys.argv[2], sys.argv[3:]
data = bytearray(open(stub, 'rb').read())
ents = []
for it in items:
    name, path = it.split('=', 1)
    b = open(path, 'rb').read()
    ents.append((name, len(data), len(b))); data += b
idx = len(data)
for name, off, ln in ents:
    nb = name.encode(); assert len(nb) < 64
    data += nb + b'\0' * (64 - len(nb)) + struct.pack('<II', off, ln)
data += struct.pack('<II', len(ents), idx) + b'DS3VRPK1'
open(out, 'wb').write(data)
print(out, len(data), 'bytes,', len(ents), 'files')
