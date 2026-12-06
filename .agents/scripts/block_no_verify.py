#!/usr/bin/env python3
"""Antigravity PreToolUse hook that blocks git --no-verify hook bypasses.

Reads a PreToolUse JSON payload from stdin and writes a JSON decision object
to stdout:
- Blocks `git commit` with `--no-verify` or `-n` (including combined short flags).
- Blocks `git push` with `--no-verify` (does NOT block `git push -n` / `--dry-run`).
- Ignores quoted commit messages (e.g. `git commit -m "add --no-verify guard"`).
- Emits `{"decision": "ask"}` for all allowed commands so default permission rules still apply.
"""

from __future__ import annotations

import json
import re
import shlex
import sys
from typing import Any

SHELL_SPLIT_RE = re.compile(r"\s*(?:&&|\|\||;|\|)\s*")
GIT_GLOBAL_VALUE_FLAGS = frozenset({"-C", "-c", "--git-dir", "--work-tree", "--namespace"})
COMMIT_VALUE_FLAGS = frozenset({"-m", "--message", "-F", "--file", "-C", "--reuse-message", "-c", "--reedit-message", "--author", "--date", "-t", "--template"})


def _tokenize(segment: str) -> list[str]:
    try:
        return shlex.split(segment, posix=True)
    except ValueError:
        return segment.split()


def _has_no_verify_bypass(command_line: str) -> tuple[bool, str]:
    for segment in SHELL_SPLIT_RE.split(command_line):
        tokens = _tokenize(segment.strip())
        if not tokens:
            continue

        exe = tokens[0].lower().rsplit("/", 1)[-1].rsplit("\\", 1)[-1]
        if exe not in ("git", "git.exe"):
            continue

        # Locate the git subcommand while skipping global flags (e.g. git -C dir commit).
        idx = 1
        subcommand = ""
        while idx < len(tokens):
            tok = tokens[idx]
            if tok in GIT_GLOBAL_VALUE_FLAGS:
                idx += 2
                continue
            if tok.startswith("-"):
                idx += 1
                continue
            subcommand = tok
            idx += 1
            break

        if subcommand not in ("commit", "push"):
            continue

        # Inspect remaining args for the subcommand, skipping option values like `-m "..."`.
        while idx < len(tokens):
            tok = tokens[idx]
            if tok == "--":
                break
            if subcommand == "commit" and tok in COMMIT_VALUE_FLAGS:
                idx += 2
                continue
            if tok == "--no-verify":
                return True, f"`git {subcommand} --no-verify` is blocked by repository policy."
            if subcommand == "commit" and tok.startswith("-") and not tok.startswith("--"):
                # Short flag cluster (e.g. `-n`, `-an`); stop checking after `m` since `-mMSG` takes inline text.
                short_flags = tok[1:]
                for ch in short_flags:
                    if ch == "m":
                        break
                    if ch == "n":
                        return True, "`git commit -n` (--no-verify) is blocked by repository policy."
            idx += 1

    return False, ""


def main() -> int:
    raw = sys.stdin.read().strip()
    if not raw:
        print(json.dumps({"decision": "ask"}))
        return 0

    try:
        payload: dict[str, Any] = json.loads(raw)
    except json.JSONDecodeError:
        print(json.dumps({"decision": "ask"}))
        return 0

    tool_call = payload.get("toolCall", {})
    args = tool_call.get("args", {}) if isinstance(tool_call, dict) else {}
    command_line = args.get("CommandLine", "") if isinstance(args, dict) else ""

    if isinstance(command_line, str) and command_line:
        blocked, reason = _has_no_verify_bypass(command_line)
        if blocked:
            print(json.dumps({
                "decision": "deny",
                "reason": f"{reason} Fix failing pre-commit/compliance checks instead of bypassing them."
            }))
            return 0

    print(json.dumps({"decision": "ask"}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
