#!/usr/bin/env python3
"""Validate project SVGs and optionally export multi-size PNGs and Win32 .ico."""

import argparse
import os
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

BRAND_DIR = os.path.join("assets", "icons")
GUI_ICON_DIR = os.path.join("apps", "gui-qt", "resources", "icons")
MAX_SVG_BYTES = 2048


def validate_svgs(dirs):
    checked = 0
    errors = []
    for d in dirs:
        if not os.path.isdir(d):
            errors.append(f"Missing directory: {d}")
            continue
        for name in sorted(os.listdir(d)):
            if not name.endswith(".svg"):
                continue
            path = os.path.join(d, name)
            size = os.path.getsize(path)
            if size == 0 or size > MAX_SVG_BYTES:
                errors.append(f"{path}: size {size} bytes outside (0, {MAX_SVG_BYTES}]")
            try:
                tree = ET.parse(path)
                root = tree.getroot()
                if not root.tag.endswith("svg"):
                    errors.append(f"{path}: root tag is not <svg>")
            except ET.ParseError as exc:
                errors.append(f"{path}: invalid XML ({exc})")
            checked += 1
    if errors:
        for e in errors:
            print(f"[FAIL] {e}")
        return False
    print(f"[OK] Validated {checked} SVG file(s) across {len(dirs)} directory(ies).")
    return True


def export_rasters(svg_path, out_dir):
    rsvg = shutil.which("rsvg-convert")
    if not rsvg:
        print("[WARN] rsvg-convert not found; skipping PNG/.ico export.")
        return
    os.makedirs(out_dir, exist_ok=True)
    for size in (16, 32, 48, 128, 256, 512):
        out_png = os.path.join(out_dir, f"tfm-gui-{size}.png")
        subprocess.run([rsvg, "-w", str(size), "-h", str(size), svg_path, "-o", out_png], check=True)
    print(f"[OK] Exported PNG rasters to {out_dir}.")


def main():
    parser = argparse.ArgumentParser(description="Validate SVGs and export optional raster icons.")
    parser.add_argument("--export-dir", default="", help="Optional output dir for PNG exports.")
    args = parser.parse_args()

    ok = validate_svgs([BRAND_DIR, GUI_ICON_DIR])
    if not ok:
        sys.exit(1)
    if args.export_dir:
        export_rasters(os.path.join(BRAND_DIR, "tfm-gui.svg"), args.export_dir)
    sys.exit(0)


if __name__ == "__main__":
    main()
