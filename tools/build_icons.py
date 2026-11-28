"""Fetch Valve's public Dota 2 icons and pack them as RGB565 indexed sprites."""

import argparse
import io
import json
import re
import struct
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import urlopen

from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
CDN = "https://cdn.cloudflare.steamstatic.com/apps/dota2/images/dota_react/"
LEGACY_CDN = "https://cdn.cloudflare.steamstatic.com/apps/dota2/images/"
FEED = "https://www.dota2.com/datafeed/{}?language=english"
SIZES = {"heroes": (64, 48), "abilities": (30, 30), "items": (30, 26)}
BACKDROP = (17, 25, 38)


def get(url):
    for attempt in range(3):
        try:
            with urlopen(url, timeout=8) as response:
                return response.read()
        except HTTPError as error:
            if error.code in (403, 404):
                return None
            if attempt == 2:
                raise
        except (URLError, TimeoutError):
            if attempt == 2:
                raise
        time.sleep(attempt + 1)


def names():
    for feed, folder, group, prefix in (
        ("herolist", "heroes", "heroes", "npc_dota_hero_"),
        ("itemlist", "items", "itemabilities", "item_"),
        ("abilitylist", "abilities", "itemabilities", ""),
    ):
        data = json.loads(get(FEED.format(feed)))["result"]["data"][group]
        for entry in data:
            key = entry["name"]
            title = entry.get("name_english_loc") or entry.get("name_loc") or ""
            if not key.startswith(prefix) or not re.fullmatch(r"[a-z0-9_]+", key):
                continue
            if folder == "abilities" and (not title or key.startswith(("special_bonus_", "item_"))):
                continue
            filename = key.removeprefix(prefix)
            if folder == "items" and filename.startswith("recipe_"):
                filename = "recipe"
            yield key, folder, filename, title if folder == "heroes" else ""


def sprite(image, width, height, title):
    with Image.open(io.BytesIO(image)) as source:
        fit = ImageOps.fit(source.convert("RGBA"), (width, height), Image.Resampling.LANCZOS)
    flat = Image.new("RGB", fit.size, BACKDROP)
    flat.paste(fit, mask=fit.getchannel("A"))
    indexed = flat.quantize(colors=16, method=Image.Quantize.MEDIANCUT)
    colors = indexed.getpalette()
    palette = [
        ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        for r, g, b in zip(colors[::3], colors[1::3], colors[2::3])
    ]
    palette += [0] * (16 - len(palette))
    pixels = indexed.tobytes()
    packed = bytes((left << 4) | right for left, right in zip(pixels[::2], pixels[1::2]))
    title = unicodedata.normalize("NFKD", title.upper()).encode("ascii", "ignore").decode("ascii")
    title = re.sub("[^A-Z0-9 .-]", "", title).strip()[:28].encode("ascii")
    return bytes((width, height, len(title))) + struct.pack(">16H", *palette[:16]) + title + packed


def icon_hash(key):
    value = 2166136261
    for char in key.encode("ascii"):
        value = ((value ^ char) * 16777619) & 0xFFFFFFFF
    return value


def desktop_portraits(cache):
    paths = sorted((cache / "heroes").glob("*.png"))
    if not paths:
        return
    tile, columns = (224, 126), 8
    width, height = tile
    sheet = Image.new("RGB", (width * columns, height * ((len(paths) + columns - 1) // columns)), BACKDROP)
    indices = {}
    for index, path in enumerate(paths):
        x, y = (index % columns) * width, (index // columns) * height
        with Image.open(path) as source:
            square = ImageOps.fit(source.convert("RGBA"), tile, Image.Resampling.LANCZOS)
            sheet.paste(square, (x, y), square.getchannel("A"))
        indices["npc_dota_hero_" + path.stem] = [x, y, width, height]
    output = ROOT / "desktop" / "assets"
    output.mkdir(parents=True, exist_ok=True)
    sheet.save(output / "hero-portraits.jpg", quality=89, optimize=True)
    (output / "hero-portraits.json").write_text(json.dumps(indices, separators=(",", ":")) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workers", type=int, default=16)
    args = parser.parse_args()
    entries = list(names())
    cache = ROOT / "temp" / "dota-icons"
    for folder in SIZES:
        (cache / folder).mkdir(parents=True, exist_ok=True)

    def fetch(task):
        folder, filename, title = task
        path = cache / folder / (filename + ".png")
        if path.is_file():
            content = path.read_bytes()
        else:
            content = get(f"{CDN}{folder}/{filename}.png")
            if not content and folder != "heroes":
                content = get(f"{LEGACY_CDN}{folder}/{filename}_lg.png")
            if not content:
                return None
            path.write_bytes(content)
        return sprite(content, *SIZES[folder], title)

    tasks = sorted({(folder, filename, title) for _, folder, filename, title in entries})
    sprites = {}
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        for count, (task, image) in enumerate(zip(tasks, pool.map(fetch, tasks)), start=1):
            if image:
                sprites[task] = image
            if count % 100 == 0:
                print(f"{count}/{len(tasks)} icons checked", flush=True)
    found = set()
    missing = []
    index = []
    counts = dict.fromkeys(SIZES, 0)
    offsets = {}
    payload = bytearray()
    for key, folder, filename, title in entries:
        task = (folder, filename, title)
        artwork = sprites.get(task)
        if artwork is None:
            missing.append((folder, key))
            continue
        key_id = icon_hash(key)
        if key_id in found:
            raise ValueError(f"Duplicate sprite key or hash for {key}")
        found.add(key_id)
        counts[folder] += 1
        if artwork not in offsets:
            offsets[artwork] = len(payload)
            payload.extend(artwork)
        index.append((key_id, offsets[artwork]))

    for key in ("npc_dota_hero_axe", "item_blink", "axe_berserkers_call"):
        if icon_hash(key) not in found:
            raise RuntimeError(f"Required sprite unavailable: {key}")
    atlas = b"GSIA" + struct.pack("<I", len(index))
    atlas += b"".join(struct.pack("<II", *entry) for entry in sorted(index))
    atlas += payload
    output = ROOT / "firmware" / "main" / "dota_icons.bin"
    output.write_bytes(atlas)
    desktop_portraits(cache)
    (cache / "missing.json").write_text(json.dumps(missing, indent=2), encoding="utf-8")
    print(f"{counts}; {len(missing)} without CDN artwork; {len(atlas):,} bytes")


if __name__ == "__main__":
    main()
