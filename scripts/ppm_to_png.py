#!/usr/bin/env python3
"""Convert a PPM image or directory of PPMs to PNG. Requires Pillow: python -m pip install Pillow."""

import argparse
from pathlib import Path
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="Path to a PPM image or directory (not recursive)")
    parser.add_argument("output", type=Path, nargs="?", help="Output file or, for directory input, output directory (default: beside input files)")
    args = parser.parse_args()
    if args.input.is_dir():
        sources = sorted(
            path for path in args.input.iterdir()
            if path.is_file() and path.suffix.lower() == ".ppm"
        )
        if not sources:
            parser.exit(1, f"No PPM files found in {args.input}\n")
        output_dir = args.output if args.output is not None else args.input
        conversions = [(source, output_dir / source.with_suffix(".png").name)
                       for source in sources]
    else:
        output_dir = None
        output = args.output if args.output is not None else args.input.with_suffix(".png")
        conversions = [(args.input, output)]

    try:
        from PIL import Image
    except ImportError:
        parser.exit(1, "Pillow is required. Install it with: python -m pip install Pillow\n")

    if output_dir is not None:
        try:
            output_dir.mkdir(parents=True, exist_ok=True)
        except OSError as error:
            parser.exit(1, f"Cannot create output directory: {error}\n")

    failed = False
    for source, output in conversions:
        try:
            with Image.open(source, formats=["PPM"]) as image:
                image.save(output, format="PNG")
            print(output)
        except (OSError, ValueError) as error:
            print(f"Conversion failed for {source}: {error}", file=sys.stderr)
            failed = True
    if failed:
        parser.exit(1)


if __name__ == "__main__":
    main()
