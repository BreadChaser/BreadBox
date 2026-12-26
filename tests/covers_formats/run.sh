#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

python3 - "$TMP" <<'PY'
import subprocess, sys
from pathlib import Path
out = Path(sys.argv[1])

def gen(name, w, h, extra):
    jpg = out / f'{name}.jpg'
    raw = out / f'{name}.rgba'
    # Deterministic rich pattern (sharp edges + gradients + color saturation)
    src = f'size={w}x{h}'
    cmd = ['magick', '-seed', '42', '-size', f'{w}x{h}', 'plasma:fractal', '-colorspace', 'sRGB', '-depth', '8', *extra, str(jpg)]
    subprocess.run(cmd, check=True)
    # Decode the JPEG back with ImageMagick to isolate our decoder vs JPEG lossiness
    subprocess.run(['magick', str(jpg), '-colorspace', 'sRGB', '-depth', '8', '-alpha', 'opaque', f'rgba:{raw}'], check=True)
    return jpg, raw, w, h

cases = [
    gen('base-420', 137, 291, ['-quality', '92', '-sampling-factor', '4:2:0']),
    gen('base-422', 137, 291, ['-quality', '92', '-sampling-factor', '4:2:2']),
    gen('base-444', 137, 291, ['-quality', '92', '-sampling-factor', '4:4:4']),
    gen('base-gray', 93, 127, ['-colorspace', 'Gray', '-quality', '90']),
    gen('base-dri', 200, 150, ['-quality', '88', '-define', 'jpeg:restart-interval=10']),
    gen('base-1x1', 1, 1, ['-quality', '95']),
    gen('base-big', 1024, 1024, ['-quality', '85', '-sampling-factor', '4:2:0']),
    gen('prog-420', 256, 320, ['-quality', '90', '-sampling-factor', '4:2:0', '-interlace', 'JPEG']),
    gen('prog-444', 193, 211, ['-quality', '90', '-sampling-factor', '4:4:4', '-interlace', 'JPEG']),
    gen('prog-gray', 120, 160, ['-colorspace', 'Gray', '-quality', '88', '-interlace', 'JPEG']),
]
# Write manifest for shell loop
lines = []
for jpg, raw, w, h in cases:
    cap = 0 if jpg.name.startswith('prog-') and w * h > 300000 else 1
    lines.append(f'{jpg} {raw} {w} {h} {cap}')
(out / 'cases.txt').write_text('\n'.join(lines) + '\n')

# Large, nonuniform images for the slow-card launch test.
for ext in ("jpg", "bmp", "png"):
    subprocess.run(["magick", "-size", "4096x4096", "gradient:red-blue", "-depth", "8",
                    ("BMP3:" if ext == "bmp" else "") + str(out / ("stop." + ext))], check=True)

# Rejected JPEGs
subprocess.run(['magick', '-size', '32x32', 'xc:red', '-colorspace', 'CMYK', str(out / 'reject-cmyk.jpg')], check=True)
subprocess.run(['magick', '-size', '4097x16', 'xc:blue', str(out / 'reject-4097.jpg')], check=True)
for ext in ("jpg", "bmp", "png"):
    subprocess.run(["magick", "-size", "3072x1100", "xc:blue", "-depth", "8", ("BMP3:" if ext == "bmp" else "") + str(out / ("scan." + ext))], check=True)
subprocess.run(['magick', '-size', '1800x1800', 'xc:green', '-sampling-factor', '4:4:4', '-interlace', 'JPEG', str(out / 'reject-huge-prog.jpg')], check=True)

# Regression fixture: grayscale SOF0 with 2x2 sampling factors (hv = 0x22)
gbytes = bytearray((out / 'base-gray.jpg').read_bytes())
i = 2
while i < len(gbytes) - 1:
    if gbytes[i] == 0xff and gbytes[i + 1] == 0xc0:
        # SOF0: len(2), P(1), H(2), W(2), Nf(1)==1, id(1), hv(1)
        assert gbytes[i + 9] == 1
        gbytes[i + 11] = 0x22
        break
    if gbytes[i] == 0xff and gbytes[i + 1] not in (0x00, 0x01, 0xd8, 0xd9) and not (0xd0 <= gbytes[i + 1] <= 0xd7):
        seglen = (gbytes[i + 2] << 8) | gbytes[i + 3]
        i += 2 + seglen
    else:
        i += 1
(out / 'gray-2x2.jpg').write_bytes(gbytes)

# Regression fixture: baseline SOF0 with ns=1 < nf=3 in SOS
pbytes = bytearray((out / 'base-420.jpg').read_bytes())
i = 2
while i < len(pbytes) - 1:
    if pbytes[i] == 0xff and pbytes[i + 1] == 0xda:
        # Rewrite SOS header: len=8 (was 12), ns=1 (was 3), keep first comp spec + Ss/Se/AhAl
        comp0 = pbytes[i + 5:i + 7]
        tail_params = pbytes[i + 11:i + 14]
        rest = pbytes[i + 14:]
        pbytes = pbytes[:i + 2] + bytes([0x00, 0x08, 0x01]) + comp0 + tail_params + rest
        break
    if pbytes[i] == 0xff and pbytes[i + 1] not in (0x00, 0x01, 0xd8, 0xd9) and not (0xd0 <= pbytes[i + 1] <= 0xd7):
        seglen = (pbytes[i + 2] << 8) | pbytes[i + 3]
        i += 2 + seglen
    else:
        i += 1
(out / 'reject-baseline-partial-sos.jpg').write_bytes(pbytes)

# Misnamed JPEG as .png
(out / 'misnamed.png').write_bytes((out / 'base-420.jpg').read_bytes())

# Small valid PNG / JPG / BMP fixtures for scan.c cache invalidation test
subprocess.run(['magick', '-size', '32x32', 'xc:#e04020', str(out / 'fix.png')], check=True)
subprocess.run(['magick', '-size', '32x32', 'xc:#20b040', '-sampling-factor', '4:2:0', str(out / 'fix.jpg')], check=True)
subprocess.run(['magick', '-size', '32x32', 'xc:#2060e0', 'BMP3:' + str(out / 'fix.bmp')], check=True)
PY

mapfile -t ARGS < <(tr ' ' '\n' < "$TMP/cases.txt")
cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
  "$ROOT/tests/covers_formats/check.c" "$ROOT/app/ui/covers_png.c" "$ROOT/app/ui/covers_pack.c" \
  $(pkg-config --cflags --libs libpng) -lm -Wl,--wrap=malloc -o "$TMP/check"
"$TMP/check" "$TMP" "${ARGS[@]}"

cc -std=gnu11 -DBB_TEST_SCAN_LAUNCH -Wl,--wrap=fread -Itests/app/host/skip -Iapp/services -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Wall -Wextra \
  -Wno-unused-function -Wno-unused-variable -g -fsanitize=address,undefined -pthread \
  "$ROOT/tests/covers_formats/scan.c" "$ROOT/app/services/bb_forwarder_icon.c" "$ROOT/app/services/bb_dns.c" \
  "$ROOT/app/ui/covers_png.c" "$ROOT/app/ui/covers_pack.c" \
  "$ROOT/app/ui/boxart.c" "$ROOT/app/ui/bb_names.c" "$ROOT/app/ui/safefile.c" \
  $(pkg-config --cflags --libs libpng libcurl) -lm -Wl,--wrap=curl_multi_poll -o "$TMP/scan"
(cd "$TMP" && "$TMP/scan" "$TMP/fix.png" "$TMP/fix.jpg" "$TMP/fix.bmp")

cc -std=c11 -Wall -Wextra -Werror -I"$ROOT/app/ui" -I"$ROOT/include/breadbox" \
    "$ROOT/tests/covers_formats/choices.c" "$ROOT/app/settings/box_choices.c" -o "$TMP/choices"
"$TMP/choices"
