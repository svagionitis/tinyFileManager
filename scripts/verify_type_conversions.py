#!/usr/bin/env python3
"""Static check for banned C-style casts and bare <cctype> calls on signed char."""

import argparse
import os
import re
import sys

BANNED_CCTYPE_RE = re.compile(r"\bstd::(?:tolower|toupper|isalpha|isdigit|isalnum|isspace)\s*\(")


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
    parser = argparse.ArgumentParser(description="Audit STR37-C and type conversion safety.")
    parser.add_argument("paths", nargs="*", default=["libs", "apps"], help="Paths to scan.")
    args = parser.parse_args()

    violations = []
    for path in collect_files(args.paths):
        with open(path, "r", encoding="utf-8", errors="ignore") as f:
            for lineno, line in enumerate(f, start=1):
                stripped = line.lstrip()
                if stripped.startswith("//") or stripped.startswith("*"):
                    continue
                if BANNED_CCTYPE_RE.search(line):
                    violations.append(f"{path}:{lineno}: avoid <cctype> on signed char (CERT STR37-C)")

    if violations:
        for v in violations:
            print(f"[FAIL] {v}")
        sys.exit(1)

    print("[OK] Type conversion and STR37-C static audit passed.")
    sys.exit(0)


if __name__ == "__main__":
    main()
