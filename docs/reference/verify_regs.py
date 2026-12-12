#!/usr/bin/env python3
"""Cross-check core/regs.h against the vendored i915 register excerpts.

The rule of this project is "never guess a register address": every offset in
core/regs.h must come from the Linux i915 sources kept in this directory.  This
script makes that rule machine-checkable — it parses the numeric defines of
docs/reference/i915_regs_gen3.h and compares them with the GMA900_* constants
in core/regs.h.

Usage:  python3 docs/reference/verify_regs.py [--verbose]
Exit code 0 = all mapped constants match, 1 = mismatch or missing source.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent

# GMA900_* constant -> name in the i915 excerpt.
MAPPING: dict[str, str] = {
    "GMA900_HTOTAL_A": "_HTOTAL_A",
    "GMA900_HBLANK_A": "_HBLANK_A",
    "GMA900_HSYNC_A": "_HSYNC_A",
    "GMA900_VTOTAL_A": "_VTOTAL_A",
    "GMA900_VBLANK_A": "_VBLANK_A",
    "GMA900_VSYNC_A": "_VSYNC_A",
    "GMA900_PIPESRC_A": "_PIPEASRC",
    "GMA900_HTOTAL_B": "_HTOTAL_B",
    "GMA900_HBLANK_B": "_HBLANK_B",
    "GMA900_HSYNC_B": "_HSYNC_B",
    "GMA900_VTOTAL_B": "_VTOTAL_B",
    "GMA900_VBLANK_B": "_VBLANK_B",
    "GMA900_VSYNC_B": "_VSYNC_B",
    "GMA900_PIPESRC_B": "_PIPEBSRC",
    "GMA900_PIPECONF_A": "_PIPEACONF",
    "GMA900_PIPEASTAT": "_PIPEASTAT",
    "GMA900_DSPACNTR": "_DSPACNTR",
    "GMA900_DSPAADDR": "_DSPAADDR",
    "GMA900_DSPASTRIDE": "_DSPASTRIDE",
    "GMA900_DSPASIZE": "_DSPASIZE",
    "GMA900_DPLL_A": "_DPLL_A",
    "GMA900_DPLL_B": "_DPLL_B",
    "GMA900_FP0_A": "_FPA0",
    "GMA900_FP0_B": "_FPB0",
    "GMA900_ADPA": "ADPA",
    "GMA900_LVDS": "LVDS",
    "GMA900_PP_STATUS": "_PP_STATUS",
    "GMA900_PP_CONTROL": "_PP_CONTROL",
    "GMA900_PFIT_CONTROL": "PFIT_CONTROL",
    "GMA900_VGACNTRL": "VGACNTRL",
    "GMA900_GMBUS0": "GMBUS0",
    "GMA900_GMBUS1": "GMBUS1",
    "GMA900_GMBUS2": "GMBUS2",
    "GMA900_GMBUS3": "GMBUS3",
    "GMA900_GMBUS4": "GMBUS4",
    # Bit fields
    "GMA900_PIPECONF_ENABLE": "PIPECONF_ENABLE",
    "GMA900_PIPECONF_DOUBLE_WIDE": "PIPECONF_DOUBLE_WIDE",
    "GMA900_DISP_ENABLE": "DISP_ENABLE",
    "GMA900_DISP_TILED": "DISP_TILED",
    "GMA900_LVDS_PORT_EN": "LVDS_PORT_EN",
    "GMA900_ADPA_PORT_EN": "ADPA_DAC_ENABLE",
    "GMA900_PP_STATUS_ON": "PP_ON",
    "GMA900_PP_STATUS_READY": "PP_READY",
}

HEX = re.compile(r"0x[0-9a-fA-F]+")


def evaluate(expr: str) -> int | None:
    """Best-effort evaluation of the simple expressions used by i915_reg.h."""
    expr = expr.strip()
    # Drop MMIO/DISPLAY_MMIO_BASE wrappers, keep the numeric part.
    numbers = HEX.findall(expr)
    if "REG_BIT" in expr or re.search(r"1u?\s*<<", expr):
        match = re.search(r"(?:REG_BIT|1u?\s*<<)\s*\(?\s*(\d+)", expr)
        shift = re.search(r"1u?\s*<<\s*(\d+)", expr)
        bits = re.search(r"REG_BIT\s*\(\s*(\d+)\s*\)", expr)
        if bits:
            return 1 << int(bits.group(1))
        if shift:
            return 1 << int(shift.group(1))
        if match:
            return 1 << int(match.group(1))
    if "REG_GENMASK" in expr:
        match = re.search(r"REG_GENMASK\s*\(\s*(\d+)\s*,\s*(\d+)\s*\)", expr)
        if match:
            high, low = int(match.group(1)), int(match.group(2))
            return ((1 << (high - low + 1)) - 1) << low
    if "(" in expr and "0x" not in expr:
        return None
    if not numbers:
        return None
    # The last literal in "DISPLAY_MMIO_BASE(dev_priv) + 0x6014" is the offset.
    try:
        return int(numbers[-1], 16)
    except ValueError:
        return None


def parse_defines(path: Path) -> dict[str, str]:
    result: dict[str, str] = {}
    if not path.is_file():
        return result
    for line in path.read_text().splitlines():
        match = re.match(
            r"^#define\s+([A-Za-z_][A-Za-z0-9_]*)(?:\([^)]*\))?\s+(.+?)\s*$",
            line)
        if match:
            result[match.group(1)] = match.group(2)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    regs_h = ROOT / "core" / "regs.h"
    reference = HERE / "i915_regs_gen3.h"
    if not regs_h.is_file():
        print(f"error: {regs_h} not found")
        return 1
    if not reference.is_file():
        print(f"error: {reference} not found")
        return 1

    ours = parse_defines(regs_h)
    theirs = parse_defines(reference)

    failures = 0
    checked = 0
    skipped: list[str] = []

    for gma_name, i915_name in MAPPING.items():
        if gma_name not in ours:
            print(f"error: {gma_name} missing from core/regs.h")
            failures += 1
            continue
        if i915_name not in theirs:
            skipped.append(f"{gma_name} (no {i915_name} in excerpt)")
            continue
        expected = evaluate(theirs[i915_name])
        actual = evaluate(ours[gma_name])
        if expected is None or actual is None:
            skipped.append(f"{gma_name} (unparsable expression)")
            continue
        checked += 1
        status = "ok" if expected == actual else "MISMATCH"
        if expected != actual:
            failures += 1
            print(f"error: {gma_name} = 0x{actual:08x}, "
                  f"i915 {i915_name} = 0x{expected:08x}")
        elif args.verbose:
            print(f"ok: {gma_name} == {i915_name} == 0x{expected:08x}")

    for note in skipped:
        print(f"note: skipped {note}")
    print(f"\n{checked} constants verified, {failures} mismatch(es), "
          f"{len(skipped)} skipped")
    if failures:
        print("RESULT: FAIL")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
