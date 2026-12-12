#!/bin/sh
# Read the loader's raw log from userdata (63 MiB in, magic "HAKIOSLG") over adb, from Lineage recovery.
# Usage: tools/read-raw-log.sh [out-file]   (default /tmp/hakios-raw.log)
set -e
OUT=${1:-/tmp/hakios-raw.log}
TMP=/tmp/hakios-raw-63m.bin
adb shell "dd if=/dev/block/by-name/userdata bs=512 skip=129024 count=2048 2>/dev/null" > "$TMP"
python3 - "$OUT" "$TMP" <<'PY'
import struct, sys
out, tmp = sys.argv[1], sys.argv[2]
d = open(tmp, 'rb').read()
magic = 0x474C534F494B4148  # "HAKIOSLG"
m = struct.unpack_from('<Q', d, 0)[0]
if m != magic:
    print('no raw log at 63 MiB (header %016x)' % m)
    raise SystemExit(2)
n = struct.unpack_from('<I', d, 8)[0]
if n == 0 or n > len(d) - 16:
    print('raw log header says %d bytes; buffer is %d' % (n, len(d)))
    raise SystemExit(3)
open(out, 'wb').write(d[16:16 + n])
print('wrote %d bytes to %s' % (n, out))
PY
