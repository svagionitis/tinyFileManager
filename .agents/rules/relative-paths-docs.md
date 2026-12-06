---
trigger: glob
globs: "**/*.md"
---

# Relative Paths in Documentation & Comments Standard

This rule mandates that all file paths, directory references, hyperlinks, asset embeds, and document references across Markdown documentation (`docs/*.md`, implementation plans, architectural specifications, `README.md`) and source code comments (`/// @file`, `/// @see`, inline notes) must strictly use **relative paths**.

---

## 1. Core Principles & Enforcements

1. **Absolute Workstation Paths Strictly Banned:**
   - Never embed machine-specific or user-specific filesystem paths (e.g., `/home/<user>/...`, `/Users/<username>/...`, `C:\Users\<username>\...`).
   - Hardcoding user directories breaks documentation portability across development machines, CI/CD runners, and automated containers.

2. **Document-Relative Markdown Hyperlinks:**
   - Hyperlinks in Markdown (`[text](target)`) must resolve relatively from the directory of the referencing document.
   - Example from a file inside `docs/` pointing to a header in `libs/`:
     - **Compliant:** `[Scanner.h](../libs/FileCore/Scanner.h)`
     - **Banned:** `[Scanner.h](/libs/FileCore/Scanner.h)` (leading root slash breaks offline and sub-path web viewing).
     - **Banned:** `[Scanner.h](/home/<user>/repo/libs/FileCore/Scanner.h)` (machine-dependent absolute path).

3. **Repository-Relative Prose & Narrative References:**
   - When mentioning filenames in text, tables, or terminal snippets without a hyperlink, use repository-relative paths without a leading slash (e.g., `libs/FileCore/Scanner.h`, `scripts/build.sh`, `.agents/rules/compliance.md`).
   - Never prefix repo paths with a leading slash (e.g., avoid `/libs/FileCore`).

4. **Doxygen `@file` Basename Rule:**
   - In source headers and translation units, the Doxygen `/// @file` tag must use the file's bare basename (e.g., `/// @file Scanner.h`) or relative path, never an absolute path or machine prefix.

5. **Cross-Platform Forward Slashes:**
   - Always use POSIX forward slashes (`/`) in documentation paths and Markdown links. Never use Windows backslashes (`\`).

6. **Asset & Image Embeds:**
   - Image and media embeds must use relative paths (e.g., `![Architecture](images/diagram.png)` or `![Flow](../docs/images/flow.png)`).

---

## 2. Architecture: Absolute vs. Relative Path Resolution

### ASCII Diagram: Path Portability Model

```
+-------------------------------------------------------------------------------+
|                       ABSOLUTE PATHS (STRICTLY BANNED)                        |
|                                                                               |
|   // Broken on other machines, CI pipelines, and web docs renderers:          |
|   See: /home/user/workspace/tinyFileManager/libs/FileCore/Scanner.h           |
|   Link: [Scanner](/home/user/workspace/tinyFileManager/libs/FileCore/Scanner.h)|
|   Root Link: [Scanner](/libs/FileCore/Scanner.h)  <-- Fails in sub-paths      |
+-------------------------------------------------------------------------------+
|                      RELATIVE PATH MODEL (MANDATORY)                          |
|                                                                               |
|   // Completely portable across workstations, Docker, and GitHub/GitLab:      |
|   From 'docs/Plan.md':      [Scanner](../libs/FileCore/Scanner.h)             |
|   From 'README.md':         [Scanner](libs/FileCore/Scanner.h)                |
|   In narrative prose:       libs/FileCore/Scanner.h                           |
|   In Doxygen header:        /// @file Scanner.h                               |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Documentation Link Resolution Architecture

```mermaid
flowchart TD
    subgraph RepoRoot["Repository Root (/)"]
        subgraph DocsDir["docs/"]
            Doc["docs/implementation_plan.md"]
        end
        subgraph LibsDir["libs/"]
            Header["libs/SyncCore/MqttCodec.h"]
        end
        subgraph AgentsDir[".agents/"]
            Rule["rules/relative-paths-docs.md"]
        end
    end

    Doc -->|"../libs/SyncCore/MqttCodec.h (VALID)"| Header
    Doc -.->|"/home/.../libs/SyncCore/... (BANNED: Absolute)"| Header
    Doc -.->|"/libs/SyncCore/... (BANNED: Root Slash)"| Header

    Rule -->|"../rules/compliance.md (VALID)"| AgentsDir
    Rule -.->|"C:/... (BANNED: Workstation Drive)"| AgentsDir
```

---

## 3. Reference Mapping Table

| Context | Banned Pattern | Compliant Pattern |
| :--- | :--- | :--- |
| **Markdown Link from `docs/*.md`** | `[Header](/libs/SyncCore/MqttCodec.h)` | `[Header](../libs/SyncCore/MqttCodec.h)` |
| **Markdown Link from root `README.md`** | `[Header](/libs/SyncCore/MqttCodec.h)` | `[Header](libs/SyncCore/MqttCodec.h)` |
| **Prose / Table Reference** | `/libs/MediaCore/NfoParser.cpp` | `libs/MediaCore/NfoParser.cpp` |
| **Doxygen File Banner** | `/// @file /home/<user>/repo/libs/Foo.h` | `/// @file Foo.h` |
| **OS Filesystem Separators** | `libs\FileCore\Scanner.h` | `libs/FileCore/Scanner.h` |
| **Local Image Embed** | `![Diagram](/home/<user>/docs/arch.png)` | `![Diagram](images/arch.png)` |

---

## 4. Verification & Automated Tooling

Verify all documentation files and headers using the project scanner:

```bash
# Scan default documentation locations (docs/, .agents/, README.md)
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py

# Scan specific files with strict verification
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/implementation_plan.md README.md --strict
```
