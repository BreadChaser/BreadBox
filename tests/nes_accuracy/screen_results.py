"""Read the visible result codes used by older NES test ROMs."""
from collections import Counter
import pathlib
import re
import subprocess


def upscale_ppm(source, destination, scale=8):
    data = pathlib.Path(source).read_bytes()
    if not data.startswith(b"P6"):
        return pathlib.Path(source)
    fields = []
    at = 2
    while len(fields) < 3:
        while data[at:at + 1].isspace():
            at += 1
        if data[at:at + 1] == b"#":
            at = data.index(b"\n", at) + 1
            continue
        end = at
        while data[end:end + 1] and not data[end:end + 1].isspace():
            end += 1
        fields.append(int(data[at:end]))
        at = end
    if data[at:at + 2] == b"\r\n":
        at += 2
    elif data[at:at + 1].isspace():
        at += 1
    width, height, maximum = fields
    if maximum != 255 or len(data) - at < width * height * 3:
        return pathlib.Path(source)

    pixels = data[at:at + width * height * 3]
    background = Counter(
        pixels[index:index + 3] for index in range(0, len(pixels), 3)
    ).most_common(1)[0][0]
    x_min, y_min, x_max, y_max = width, height, -1, -1
    for y in range(height):
        row = pixels[y * width * 3:(y + 1) * width * 3]
        for x in range(width):
            if row[x * 3:x * 3 + 3] != background:
                x_min = min(x_min, x)
                y_min = min(y_min, y)
                x_max = max(x_max, x)
                y_max = max(y_max, y)
    if x_max < x_min or y_max < y_min:
        return pathlib.Path(source)

    crop_width = x_max - x_min + 1
    crop_height = y_max - y_min + 1
    rows = []
    for y in range(y_min, y_max + 1):
        start = (y * width + x_min) * 3
        row = pixels[start:start + crop_width * 3]
        enlarged = b"".join(row[x * 3:x * 3 + 3] * scale for x in range(crop_width))
        rows.extend([enlarged] * scale)
    destination = pathlib.Path(destination)
    destination.write_bytes(
        f"P6\n{crop_width * scale} {crop_height * scale}\n255\n".encode()
        + b"".join(rows)
    )
    return destination


def classify_screen(text, rom, pixel_hash=None):
    normalized = text.upper().replace("O", "0")
    compact = re.sub(r"[^A-Z0-9]", "", normalized)
    legacy_prefixes = ("blargg_apu_2005.07.30/", "blargg_ppu_tests_2005.09.15b/")
    if rom.startswith(legacy_prefixes) and pixel_hash:
        # These FNV fingerprints were visually checked against the ROMs'
        # published numeric result-code legend. An unknown image stays unscored.
        codes = {
            "5edcef488aa28bb0": 1,
            "ddfcf7fa66352c7a": 5,
            "e6f955ffbbbcf5bc": 3,
            "99830e2899948411": 4,
            "45c53184aff34ee0": 1,
            "86bd0e4899ca6873": 2,
        }
        code = codes.get(pixel_hash)
        if code is not None:
            if rom.endswith("power_up_palette.nes") and code == 2:
                return "hardware-specific"
            return "pass" if code == 1 else "fail"
    if rom.startswith("dmc_dma_during_read4/") and pixel_hash:
        if pixel_hash in {"0ed71914f5b413a3", "567870b741a89eff"}:
            return "fail"
    if rom.startswith(("blargg_apu_2005.07.30/", "blargg_ppu_tests_2005.09.15b/")):
        match = re.search(r"(?:S|5)?0?([1-9])\b", normalized)
        if match:
            code = int(match.group(1))
            if rom.endswith("power_up_palette.nes") and code == 2:
                return "hardware-specific"
            return "pass" if code == 1 else "fail"
    if rom.endswith("dma_2007_read.nes"):
        if re.search(r"(?:159A7A8F|5E3DF9C4)", normalized):
            return "pass"
        if re.search(r"[0-9A-F]{8}", normalized):
            return "fail"
    if rom.endswith("double_2007_read.nes"):
        if re.search(r"(?:85CFD627|F018C287|440EF923|E52F41A5)", normalized):
            return "pass"
        if re.search(r"[0-9A-F]{8}", normalized):
            return "fail"
    passed = bool(
        re.search(r"\bpass(?:ed)?\b|\bpacc|\ball tests complete\b", text, re.I)
        or "PACC" in compact
    )
    failed = bool(re.search(
        r"\bfail(?:ed)?\b|\berror\b|\bres[a-z]*\b|\bled\b|too late|too soon|not handled",
        text, re.I,
    ))
    if passed != failed:
        return "pass" if passed else "fail"
    return "no-status"


def read_screen_text(path):
    path = pathlib.Path(path)
    if not path.exists():
        return ""
    image = upscale_ppm(path, path.with_suffix(".large.ppm"))
    text = []
    for psm in (6, 11):
        result = subprocess.run(
            ["tesseract", str(image), "stdout", "--psm", str(psm)],
            capture_output=True, text=True, timeout=30, check=False,
        )
        text.append(" ".join(result.stdout.split()))
    return " / ".join(text)
