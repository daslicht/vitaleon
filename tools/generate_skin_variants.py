#!/usr/bin/env python3
"""Keep the current blue skin and generate a separately switchable warm gold set."""
import copy
import json
import re
import shutil
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SKINS = ROOT / "skins"
SOURCES = ("TUI.json", "TUI - Force.json")
GOLD_PREFIX = "gold-"


def warm_hue(hue: int) -> int:
    """Map cool accent hues to distinct amber, gold, and copper hues (HSV 0..255)."""
    if hue < 12 or hue >= 242:
        return 10  # copper / warm coral
    if hue < 64:
        return 34  # gold
    if hue < 125:
        return 18  # orange
    if hue < 170:
        return 22  # amber
    if hue < 205:
        return 30  # honey gold
    if hue < 236:
        return 36  # yellow gold
    return 12


HUE_LUT = [warm_hue(h) for h in range(256)]
COLOR_RE = re.compile(r"^[0-9a-fA-F]{8}$")


def warm_argb(value: str) -> str:
    alpha, rgb_hex = value[:2], value[2:]
    rgb = Image.new("RGB", (1, 1), "#" + rgb_hex)
    hsv = rgb.convert("HSV")
    h, s, v = hsv.split()
    h = h.point(HUE_LUT)
    r, g, b = Image.merge("HSV", (h, s, v)).convert("RGB").getpixel((0, 0))
    return f"{alpha}{r:02x}{g:02x}{b:02x}"


def image_refs(node):
    if isinstance(node, dict):
        for value in node.values():
            yield from image_refs(value)
    elif isinstance(node, list):
        for value in node:
            yield from image_refs(value)
    elif isinstance(node, str) and node.endswith(".png"):
        yield node


def transform(node):
    if isinstance(node, dict):
        result = {}
        for key, value in node.items():
            if isinstance(value, str) and ("colour" in key.lower() or "color" in key.lower()) and COLOR_RE.fullmatch(value):
                result[key] = warm_argb(value)
            else:
                result[key] = transform(value)
        return result
    if isinstance(node, list):
        return [transform(value) for value in node]
    if isinstance(node, str) and node.endswith(".png"):
        return GOLD_PREFIX + node
    return node


def make_gold_image(source: Path, destination: Path) -> None:
    rgba = Image.open(source).convert("RGBA")
    rgb = rgba.convert("RGB")
    h, s, v = rgb.convert("HSV").split()
    h = h.point(HUE_LUT)
    warm = Image.merge("HSV", (h, s, v)).convert("RGB")
    warm.putalpha(rgba.getchannel("A"))
    warm.save(destination)


def main() -> None:
    documents = {}
    blue_sources = {}
    for name in SOURCES:
        stem = "TUI - Force" if name == "TUI - Force.json" else "TUI"
        blue_path = SKINS / f"{stem} Blue.json"
        active_path = SKINS / name
        active = json.loads(active_path.read_text())
        active_is_gold = any(image.startswith(GOLD_PREFIX) for image in image_refs(active))
        source_path = blue_path if active_is_gold and blue_path.is_file() else active_path
        documents[name] = json.loads(source_path.read_text())
        blue_sources[name] = source_path
    refs = sorted({image for document in documents.values() for image in image_refs(document)})
    if any(Path(image).name != image for image in refs):
        raise SystemExit("Skin image references must be file names")

    for image in refs:
        source = SKINS / image
        if not source.is_file():
            raise SystemExit(f"Missing source skin image: {image}")
        make_gold_image(source, SKINS / (GOLD_PREFIX + image))

    for source_name, document in documents.items():
        stem = "TUI - Force" if source_name == "TUI - Force.json" else "TUI"
        blue_path = SKINS / f"{stem} Blue.json"
        if blue_sources[source_name] != blue_path:
            shutil.copyfile(blue_sources[source_name], blue_path)
        gold = transform(copy.deepcopy(document))
        (SKINS / f"{stem} Gold.json").write_text(json.dumps(gold, indent=2) + "\n")

    print(f"Generated blue and gold variants for {len(SOURCES)} layouts; recolored {len(refs)} referenced images.")


if __name__ == "__main__":
    main()
