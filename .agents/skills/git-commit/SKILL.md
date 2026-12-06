---
name: git-commit
description: >-
  Use this skill when composing, reviewing, or generating Git commit messages conforming to Conventional Commits 1.0.0.
---

# Git Commit Guidelines

When writing a commit message, follow these 6 strict formatting rules alongside the **Conventional Commits 1.0.0** specification.

---

## 1. Commit Workflow & Formatting Architecture

```
+-------------------------------------------------------------------------------+
|                       CONVENTIONAL COMMIT ARCHITECTURE                        |
|                                                                               |
|   <type>(<scope>): <short imperative description>                             |
|                                                                               |
|   [optional body explaining WHY and WHAT (wrapped at 72 chars)]               |
|                                                                               |
|   [optional footer(s): Fixes: #123, BREAKING CHANGE: ...]                     |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    A["Proposed Commit"] --> B{"1. Type & Scope"}
    B -->|feat, fix, refactor, docs...| C{"2. Subject Line"}
    
    C -->|Imperative mood, &lt;= 50 chars, no trailing period| D{"3. Body (Optional)"}
    C -->|Exceeds limit or past tense| C_FAIL["FAIL: Shorten & use imperative mood"]
    
    D -->|Wrapped at 72 chars, explains why/what| E{"4. Footers"}
    E -->|Refs, Fixes, BREAKING CHANGE| F["COMMIT APPROVED"]
```

---

## 2. General Git Formatting Rules

- **Rule 1:** Separate the subject line from the body with a single blank line.
- **Rule 2:** Limit the subject line to 50 characters (72 is the absolute hard limit).
- **Rule 3:** Do not end the subject line with a period.
- **Rule 4:** Use the imperative mood in the subject line (e.g., "fix bug," "add feature," not "fixed" or "adds").
  - *Test formula:* It must complete the sentence: *"If applied, this commit will [your subject line here]"*.
- **Rule 5:** Wrap the body text manually at 72 characters to prevent formatting issues in terminal pagers.
- **Rule 6:** Use the body to explain **what and why** vs. how. Assume the diff explains the how; the commit message must explain context, motivation, and safety implications.

---

## 3. Conventional Commits 1.0.0 Specification

Commit messages must adhere to the structural layout:

```text
<type>[optional scope][!]: <description>

[optional body]

[optional footer(s)]
```

### Types
- **`feat`**: Introduces a new feature or functionality.
- **`fix`**: Patches a bug or regression.
- **`docs`**: Documentation changes only.
- **`style`**: Formatting, whitespace, or naming with no logic change.
- **`refactor`**: Code restructuring that neither fixes a bug nor adds a feature.
- **`perf`**: Code modifications improving algorithmic performance or memory footprint.
- **`test`**: Adding missing tests, updating unit fixtures, or benchmarks.
- **`build`**: Changes affecting the build system (CMake, package scripts).
- **`ci`**: Continuous integration configuration or GitHub Actions scripts.
- **`chore`**: Maintenance, tooling configuration, or miscellaneous housekeeping.
- **`revert`**: Reverts a previous commit.

### Canonical Scopes for this Repository
Select a scope matching the affected subsystem:

| Scope | Target Subsystem | Example |
| :--- | :--- | :--- |
| `filecore` | Scanning, hashing, renaming, tasks | `feat(filecore): add dry-run preview to renamer` |
| `mediacore` | Media entities, NFO XML, probe, catalog | `fix(mediacore): escape XML entities in movie.nfo` |
| `scraper` | Scraper SPI, TMDb/TVDb/OMDb, meta-scraper | `feat(scraper): add TMDb rate-limit backoff` |
| `sync` | MQTT v3.1.1 codec, sync engine, conflicts | `fix(sync): reject path traversal in sync manifest` |
| `qt` | Qt6 adapters (`libs/FileManagerQt`) | `feat(qt): add async QAbstractTableModel for movies` |
| `cli` | Command-line client (`apps/cli`) | `feat(cli): add batch scrape subcommand` |
| `tui` | Interactive terminal UI (`apps/tui`) | `feat(tui): add split-pane movie inspector` |
| `gui` | Qt6 desktop GUI (`apps/gui-qt`) | `feat(gui): add artwork gallery inspector panel` |
| `core` | Cross-cutting core utilities | `refactor(core): enforce zero Qt include rule` |
| `tests` | Unit, integration, and fuzz suites | `test(sync): add fragmented MQTT publish fixtures` |

---

## 4. Breaking Changes & Footers

- Breaking changes must include a `!` before the colon or a footer starting with `BREAKING CHANGE: `:
  ```text
  refactor(mediacore)!: require ReleaseYear in Movie::setYear()
  
  Replace raw uint16_t year with type-safe ReleaseYear value object
  to reject invalid release years at construction time.
  
  BREAKING CHANGE: `Movie::setYear()` signature changed.
  ```
- Reference tickets or pull requests in footers:
  ```text
  Fixes: #123
  Refs: #456
  ```
