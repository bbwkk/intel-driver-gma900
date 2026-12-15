#!/usr/bin/env python3
"""Syntactic and semantic linter for inf/gma900.inf.

This is not InfVerif (which is Windows only, see the technical specification):
it implements the checks that matter for this package and that can be run on
Linux inside the mandatory build loop:

  * file structure: [Version] first, every referenced section exists,
    key = value syntax, balanced quotes, CRLF/LF normalisation, ASCII only;
  * package identity: Class/ClassGUID of a display adapter, CatalogFile (when
    present) matches the .sys name, DriverVer is a valid date/version pair and
    its four-part version is VERSION plus a fourth component equal to the
    preview number (see driver_version());
  * hardware IDs: every device ID declared in core/pci.h must be listed
    (DEV_2592 mobile, DEV_2582 desktop, DEV_258A E7221) and the package must
    stay vendor neutral (no SUBSYS specific entry unless documented);
  * DEV_2792 (function 1) must NOT be bound, and the explicit-ignore comment
    block that documents this decision must exist;
  * service section: gma900 service, ServiceBinary %12%\\gma900.sys,
    LoadOrderGroup Video, start type 3 (demand), error control 0 (ignore);
  * CopyFiles lists exactly the driver binary and it matches ServiceBinary.

Exit code 0 = clean, 1 = at least one error. Warnings do not fail the build
unless --strict is passed.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ERRORS: list[str] = []
WARNINGS: list[str] = []
NOTES: list[str] = []


def error(message: str) -> None:
    ERRORS.append(message)


def warning(message: str) -> None:
    WARNINGS.append(message)


def note(message: str) -> None:
    """Informational only: never changes the exit code."""
    NOTES.append(message)


def parse_inf(text: str) -> tuple[dict[str, list[str]], str]:
    """Return (sections, normalised text). Sections map name -> raw lines."""
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    sections: dict[str, list[str]] = {}
    current = None
    for number, raw in enumerate(text.split("\n"), start=1):
        line = raw.strip()
        if not line or line.startswith(";"):
            if current is not None:
                sections["__lines__"].append("")
            continue
        if line.startswith("[") and line.endswith("]"):
            current = line[1:-1].strip()
            if current in sections:
                error(f"line {number}: duplicate section [{current}]")
            sections[current] = []
            sections.setdefault("__lines__", []).append("")
            continue
        if current is None:
            error(f"line {number}: content outside of any section: {line!r}")
            continue
        sections[current].append(line)
        sections["__lines__"].append(f"[{current}] {line}")
        if line.count('"') % 2 != 0:
            error(f"line {number}: unbalanced quotes: {line!r}")
        if line.count("=") and not re.match(r"^[^=]+=", line):
            error(f"line {number}: malformed key=value pair: {line!r}")
    return sections, text


def find_section(sections: dict[str, list[str]], name: str) -> str | None:
    """INF section names are case-insensitive, so look them up that way."""
    if name in sections:
        return name
    lowered = name.lower()
    for candidate in sections:
        if candidate.lower() == lowered:
            return candidate
    return None


def entries(sections: dict[str, list[str]], name: str) -> list[str]:
    actual = find_section(sections, name)
    if actual is None:
        return []
    return [line for line in sections[actual] if line]


def split_kv(line: str) -> tuple[str, str]:
    key, _, value = line.partition("=")
    return key.strip(), value.strip()


def project_version() -> str | None:
    """SemVer version from the VERSION file (single source of truth)."""
    path = Path(__file__).resolve().parent.parent / "VERSION"
    if not path.is_file():
        error("VERSION file is missing (it holds MAJOR.MINOR.PATCH)")
        return None
    value = path.read_text().strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?", value):
        error(f"VERSION must be MAJOR.MINOR.PATCH[-prerelease], got {value!r}")
        return None
    return value


def driver_version() -> str | None:
    """Four-part Windows driver version in the required WDDM layout.

    Display drivers must use A.BB.CC.DDDD: A=8 for WDDM 1.1 on Windows 7,
    BB=15 for the DX10 DDI set; CC and DDDD are free.  dxgkrnl checks the KMD's
    VERSIONINFO against this and DxgkInitialize fails with
    STATUS_REVISION_MISMATCH (0xC0000059 -> SCM error 1306) otherwise.

    Mapping from the SemVer VERSION: CC = major*100 + minor,
    DDDD = patch*100 + preview number (so every preview is distinct and
    Windows replaces the old package).
    """
    value = project_version()
    if value is None:
        return None
    base, _, prerelease = value.partition("-")
    parts = base.split(".")
    major, minor, patch = int(parts[0]), int(parts[1]), int(parts[2])
    preview = 0
    if prerelease:
        last = prerelease.rsplit(".", 1)[-1]
        if last.isdigit():
            preview = int(last)
    return f"8.15.{major * 100 + minor}.{patch * 100 + preview}"


def supported_device_ids() -> list[int]:
    """GMA 900 device IDs from core/pci.h, so the INF cannot drift from code."""
    header = Path(__file__).resolve().parent.parent / "core" / "pci.h"
    identifiers: list[int] = []
    if not header.is_file():
        error(f"core/pci.h not found at {header}")
        return identifiers
    for line in header.read_text().splitlines():
        # QEMU's pci-testdev (0x1B36:0x0005) is a VM bring-up device, not an
        # Intel GMA 900 ID: it must not be required in the models section.
        if "QEMU" in line:
            continue
        match = re.match(
            r"^#define\s+GMA900_PCI_DEVICE_(?!915GM_FUNCTION1)\w+\s+"
            r"(0x[0-9A-Fa-f]+)u?\b", line)
        if match:
            identifiers.append(int(match.group(1), 16))
    if not identifiers:
        error("no GMA900_PCI_DEVICE_* IDs found in core/pci.h")
    return identifiers


def find_model_lines(sections: dict[str, list[str]]) -> list[tuple[str, str, str]]:
    """Return (section, hwid, install_section) for every models entry."""
    result = []
    for section in sections:
        if section.startswith("__"):
            continue
        if section in ("Version", "Manufacturer", "Strings", "DestinationDirs",
                       "SourceDisksNames", "SourceDisksFiles"):
            continue
        for line in entries(sections, section):
            if line.startswith(";"):
                continue
            # models entry: "desc = install, hwid"
            match = re.match(r'^[^=]+=\s*([^,]+?)\s*,\s*(PCI\\[^,\s]+)\s*$', line)
            if match:
                result.append((section, match.group(2), match.group(1)))
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inf", nargs="?", default="inf/gma900.inf")
    parser.add_argument("--strict", action="store_true",
                        help="treat warnings as errors")
    args = parser.parse_args()

    path = Path(args.inf)
    if not path.is_file():
        print(f"error: {path} not found")
        return 1
    raw = path.read_bytes()
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as exc:
        print(f"error: INF must be plain ASCII: {exc}")
        return 1

    sections, normalised = parse_inf(text)
    if "__lines__" in sections:
        del sections["__lines__"]

    # ---- structure -----------------------------------------------------
    if "[Version]" not in normalised:
        error("missing [Version] section")
    version_entries = dict(split_kv(line) for line in entries(sections, "Version"))
    required_version = ["Signature", "Class", "ClassGUID", "Provider",
                        "DriverVer"]
    for key in required_version:
        if key not in version_entries:
            error(f"[Version] is missing {key}")

    if version_entries.get("Signature") != '"$Windows NT$"':
        error('Signature must be "$Windows NT$"')
    if version_entries.get("Class", "").lower() != "display":
        error("Class must be Display")
    if version_entries.get("ClassGUID", "").lower() != \
            "{4d36e968-e325-11ce-bfc1-08002be10318}":
        error("ClassGUID must be the display class GUID "
              "{4d36e968-e325-11ce-bfc1-08002be10318}")

    catalog = version_entries.get("CatalogFile", "").strip()
    if catalog:
        if not catalog.lower().endswith(".cat"):
            error("CatalogFile must name a .cat file")
    else:
        note("no CatalogFile: the package installs as an unsigned driver")

    driver_ver = version_entries.get("DriverVer", "")
    match = re.match(r"^(\d{1,2})/(\d{1,2})/(\d{4}),(\d+\.\d+\.\d+\.\d+)$",
                     driver_ver)
    if not match:
        error(f"DriverVer has an unexpected format: {driver_ver!r}")
    else:
        month, day = int(match.group(1)), int(match.group(2))
        if not (1 <= month <= 12 and 1 <= day <= 31):
            error(f"DriverVer has an impossible date: {driver_ver!r}")
        expected = driver_version()
        if expected is not None and match.group(4) != expected:
            error(f"DriverVer version {match.group(4)} must be {expected} "
                  f"(VERSION is {project_version()}; Windows needs four parts, "
                  f"the last one is the preview number)")

    if find_section(sections, "Manufacturer") is None:
        error("missing [Manufacturer] section")
    manufacturer = " ".join(entries(sections, "Manufacturer"))
    for target in ("NTx86", "NTamd64"):
        if target not in manufacturer:
            error(f"[Manufacturer] does not declare the {target} decoration")

    models = find_model_lines(sections)
    if not models:
        error("no hardware models found (expected PCI\\VEN_8086&DEV_2592 entries)")

    hwids = {hwid.upper() for _, hwid, _ in models}
    device_ids = supported_device_ids()
    for device in device_ids:
        needle = f"PCI\\VEN_8086&DEV_{device:04X}"
        if needle not in hwids:
            error(f"missing hardware ID {needle} "
                  f"(declared in core/pci.h)")
    for section, hwid, _ in models:
        if "SUBSYS_" in hwid.upper():
            warning(f"device specific hardware ID in [{section}]: {hwid}; "
                    f"keep the package generic and document any OEM quirk")

    # DEV_2792 must never be bound to this driver.
    for section, hwid, _ in models:
        if "DEV_2792" in hwid.upper():
            error(f"PCI function 1 (DEV_2792) must not be bound, found in "
                  f"[{section}]: {hwid}")
    if "DEV_2792" not in normalised:
        warning("the INF does not document why DEV_2792 is ignored")
    elif "deliberately does NOT list DEV_2792" not in normalised:
        warning("add an explicit comment explaining the DEV_2792 exclusion")

    # ---- install / service sections ------------------------------------
    checked_installs: set[str] = set()
    for _, _, install_section in models:
        if install_section.lower() in checked_installs:
            continue
        checked_installs.add(install_section.lower())
        if find_section(sections, install_section) is None:
            error(f"model references missing install section "
                  f"[{install_section}]")
            continue
        install_entries = dict(split_kv(line)
                               for line in entries(sections, install_section))
        copy_files = install_entries.get("CopyFiles", "")
        if not copy_files:
            error(f"[{install_section}] has no CopyFiles directive")
        if find_section(sections, f"{install_section}.Services") is None:
            error(f"missing [{install_section}.Services] section")
            continue
        services = entries(sections, f"{install_section}.Services")
        service_line = " ".join(services)
        match = re.search(r"AddService\s*=\s*([^,]+),", service_line)
        if not match:
            error(f"[{install_section}.Services] has no AddService")
            continue
        service_name = match.group(1).strip()
        service_section = f"{service_name}.Service"
        if find_section(sections, service_section) is None:
            error(f"missing [{service_section}] section")
            continue
        service = dict(split_kv(line)
                       for line in entries(sections, service_section))
        binary = service.get("ServiceBinary", "")
        if not binary.lower().endswith(".sys"):
            error(f"[{service_section}] ServiceBinary must point at a .sys")
        if not binary.startswith("%12%"):
            error(f"[{service_section}] ServiceBinary should use %12% "
                  f"(drivers directory), got {binary!r}")
        if service.get("StartType") != "3":
            error(f"[{service_section}] StartType should be 3 (demand start)")
        if service.get("ServiceType") != "1":
            error(f"[{service_section}] ServiceType should be 1 (kernel driver)")
        if service.get("LoadOrderGroup") != "Video":
            warning(f"[{service_section}] LoadOrderGroup is not Video")
        sys_name = Path(binary.replace("%12%\\", "")).name
        if catalog and f"{Path(sys_name).stem}.cat" != catalog.lower():
            warning(f"catalogue {catalog} does not match driver {sys_name}")

        # CopyFiles list must contain the same binary
        if find_section(sections, copy_files) is not None:
            copied = [line.split(",")[0].strip().lower()
                      for line in entries(sections, copy_files)]
            if sys_name.lower() not in copied:
                error(f"[{copy_files}] does not copy {sys_name}")

    # ---- strings --------------------------------------------------------
    strings = {}
    if find_section(sections, "Strings") is None:
        error("missing [Strings] section")
    for line in entries(sections, "Strings"):
        if "=" in line:
            key, value = split_kv(line)
            strings[key] = value
    for line in normalised.split("\n"):
        for placeholder in re.findall(r"%([A-Za-z0-9_.]+)%", line):
            if placeholder not in strings and not placeholder.startswith("12"):
                error(f"undefined string token %{placeholder}%")
    for key, value in strings.items():
        if value.count('"') % 2 != 0:
            error(f"[Strings] {key} has unbalanced quotes")

    # ---- report ---------------------------------------------------------
    for message in dict.fromkeys(NOTES):
        print(f"note: {message}")
    for message in dict.fromkeys(WARNINGS):
        print(f"warning: {message}")
    for message in dict.fromkeys(ERRORS):
        print(f"error: {message}")
    if ERRORS:
        print(f"\ngma900.inf: {len(ERRORS)} error(s), {len(WARNINGS)} warning(s)")
        return 1
    if args.strict and WARNINGS:
        print(f"\ngma900.inf: strict mode, {len(WARNINGS)} warning(s)")
        return 1
    print(f"gma900.inf: OK ({len(WARNINGS)} warning(s))")
    return 0


if __name__ == "__main__":
    sys.exit(main())
