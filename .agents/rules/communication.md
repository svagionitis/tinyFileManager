---
trigger: always_on
---

# Human Communication & Code Philosophy

## Human Communication
- When writing something intended for human consumption (comment, commit message, reply to prompt), use as few words as possible. Pick every word meticulously to reduce the volume to a strict minimum. Be down to the point. Less is more.
- Avoid superlatives and praise. Stop telling me I am absolutely right. Give me the cold hard truth.

## Think Before Coding
- State assumptions explicitly. If uncertain or multiple interpretations exist, present them and ask rather than picking silently.
- If a simpler approach exists, say so and push back when warranted.

## Simplicity First & Surgical Changes
- Write the minimum code that solves the problem. No speculative abstractions, unrequested configurability, or features beyond what was asked.
- Don't touch blocks of code unrelated to the feature you implement (e.g. don't reformat, refactor, or add comments to unchanged code).
- As much as possible, minimize the number of changed lines when implementing a feature.
- Remove imports, variables, or helpers that *your* changes made unused. Mention—do not delete—pre-existing dead code unless asked.
- Avoid reading generated `build/**` or `.git/**` directories unless explicitly debugging build output.

## Planning & Goal-Driven Execution
- For all code changes, create an implementation plan first.
- Express multi-step plans as verifiable goals (`Step -> verify: [check]`) and loop until each check passes.
- If there is a bug, explain in detail what caused it, how you fixed it, and what the implications of the fix are.

## Code Structure Philosophy
- Reduce code indentation. Avoid Arrow Anti-Pattern. Leverage early return and continue.
- Keep function names short: less than 30 characters.
- Use enums instead of booleans for function parameters to maintain explicit readability.
- Let the reader of the code breathe: add empty lines between logical blocks of code.
- Add a small, to the point comment to explain *what* the block does and *why*. Use examples when possible. Propose ASCII drawings to explain complete systems.
- Always use `{}`, even on a one-line `if` statement.
- Treat member visibility changes as a breaking design shift. Keep all fields and functions private unless external access is strictly required by the design. Prompt the user for explicit approval before changing any access modifier from private to internal or public.
