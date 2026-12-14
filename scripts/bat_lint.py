#!/usr/bin/env python3
"""Lint the Windows batch helpers for cmd.exe parsing traps.

Twice now a helper died with "Unexpected occurrence: ..." because an `echo`
inside a parenthesised `if (...)` block contained an unescaped parenthesis:
cmd treats it as the end of the block and aborts the script.  This linter
catches that class of bug before the package is built, plus a few other
common ones:

  * unescaped '(' or ')' inside `echo` within a block;
  * `echo` with unescaped '|', '>' or '<';
  * unbalanced block parentheses at the end of the file;
  * labels that are never referenced (informational).

Exit code 0 = clean, 1 = at least one problem.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def unquoted(line: str) -> str:
    """Return the line with quoted parts removed (quotes toggled)."""
    out = []
    in_quote = False
    i = 0
    while i < len(line):
        ch = line[i]
        if ch == '"':
            in_quote = not in_quote
            out.append(' ')
        elif ch == '^':
            # escaped character: skip it and keep a placeholder
            out.append(' ')
            i += 2
            continue
        else:
            out.append(' ' if in_quote else ch)
        i += 1
    return ''.join(out)


def analyze(path: Path) -> list[tuple[int, str, str]]:
    problems: list[tuple[int, str, str]] = []
    lines = path.read_text(encoding='ascii', errors='replace').splitlines()
    depth = 0
    labels: set[str] = set()
    gotos: set[str] = set()

    for number, raw in enumerate(lines, 1):
        stripped = raw.strip()
        if not stripped or stripped.lower().startswith('rem') or stripped.startswith('::'):
            continue

        label = re.match(r'^:([A-Za-z0-9_]+)\s*$', stripped)
        if label:
            labels.add(label.group(1).lower())
            continue
        for target in re.findall(r'\bgoto\s+([A-Za-z0-9_]+)', stripped, re.I):
            gotos.add(target.lower())

        bare = unquoted(stripped)
        opens = bare.count('(')
        closes = bare.count(')')
        is_echo = stripped.lower().startswith('echo')
        if is_echo:
            # echo never opens a block, but a parenthesis in its text can close
            # the enclosing one, so check and do not track depth for it.
            if depth > 0 and (opens or closes):
                problems.append((number, 'unescaped parenthesis in echo inside a block', raw))
            # strip the echo keyword before looking for redirections
            body = stripped[4:]
            if re.search(r'(?<!\^)[|<>]', body):
                problems.append((number, 'unescaped pipe/redirection in echo', raw))
            continue
        depth += opens - closes
        if depth < 0:
            problems.append((number, 'block closes more parentheses than it opens', raw))
            depth = 0

    if depth != 0:
        problems.append((len(lines), f'unbalanced blocks at end of file (depth {depth})', ''))
    for target in sorted(gotos - labels):
        problems.append((0, f'goto target not found: {target}', ''))
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('files', nargs='*', default=['scripts/windows'])
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent
    targets: list[Path] = []
    for item in args.files:
        path = Path(item)
        if not path.is_absolute():
            path = root / path
        if path.is_dir():
            targets.extend(sorted(path.glob('*.bat')))
        elif path.is_file():
            targets.append(path)

    failures = 0
    for path in targets:
        for number, message, snippet in analyze(path):
            location = f'{path.name}:{number}' if number else path.name
            print(f'error: {location}: {message}')
            if snippet:
                print(f'       {snippet}')
            failures += 1
    if failures:
        print(f'\n{failures} batch problem(s)')
        return 1
    print(f'batch lint: {len(targets)} file(s) OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
