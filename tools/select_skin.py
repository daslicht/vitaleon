#!/usr/bin/env python3
"""Select the blue or gold MPC/Force skin before building and deploying."""
import argparse
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SKINS = ROOT / "skins"

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("theme", choices=("blue", "gold"))
theme = parser.parse_args().theme.title()

for variant, active in ((f"TUI {theme}.json", "TUI.json"),
                        (f"TUI - Force {theme}.json", "TUI - Force.json")):
    source = SKINS / variant
    if not source.is_file():
        raise SystemExit(f"Missing {source.name}; run tools/generate_skin_variants.py first")
    shutil.copyfile(source, SKINS / active)

print(f"Selected {theme} skin. Build and deploy to apply it to the device.")
