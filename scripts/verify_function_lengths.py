#!/usr/bin/env python3
"""Verify C++ function names remain strictly under 30 characters."""

import argparse
import os
import re
import sys

FUNC_DEF_RE = re.compile(
    r"^\s*(?:[\w:<>&*\s]+?)\s+(?:[\w:]+::)?([A-Za-z_][A-Za-z0-9_]*)\s*\([^;]*\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?(?:final\s*)?\{",
    re.MULTILINE,
)

SKIP_NAMES = {"if", "for", "while", "switch", "catch", "TEST", "TEST_F", "TEST_P"}


def collect_files(paths):
    result = []
    for p in paths:
        if os.path.isfile(p):
            result.append(p)
        elif os.path.isdir(p):
            for root, _, files in os.walk(p):
                for name in files:
                    if name.endswith((".h", ".hpp", ".cpp")):
                        result.append(os.path.join(root, name))
    return sorted(set(result))


def main():
    parser = argparse.ArgumentParser(description="Check C++ function name lengths (< 30 chars).")
    parser.add_argument("paths", nargs="*", default=["libs", "apps"], help="Paths to scan.")
    parser.add_argument("--max-len", type=int, default=29, help="Max allowed function name length.")
    args = parser.parse_args()

    violations = []
    for path in collect_files(args.paths):
        with open(path, "r", encoding="utf-8", errors="ignore") as f:
            content = f.read()
        for m in FUNC_DEF_RE.finditer(content):
            name = m.group(1)
            if name in SKIP_NAMES:
                continue
            if len(name) > args.max_len:
                line = content.count("\n", 0, m.start()) + 1
                violations.append(f"{path}:{line}: function '{name}' length {len(name)} > {args.max_len}")

    if violations:
        for v in violations:
            print(f"[FAIL] {v}")
        sys.exit(1)

    print("[OK] All scanned function names are under 30 characters.")
    sys.exit(0)


if __name__ == "__main__":
    main()
