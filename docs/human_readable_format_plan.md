# Human-Readable File Size & Date-Time Formatting — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective

Replace raw byte counts (`Size (B)`) and epoch milliseconds (`Modified (ms)`) in human-facing views with readable file sizes (`B`, `KB`, `MB`, `GB`, `TB`, `PB`) and formatted date-time strings (`YYYY-MM-DD HH:MM:SS`), while preserving numeric sorting in Qt table views and machine-readable JSON output in `tfm-cli`.

---

## 2. Architecture

### ASCII Diagram: Shared Tier 1 Formatter Across Clients

```text
+-------------------------------------------------------------------------------+
|               HUMAN-READABLE SIZE & DATE-TIME FORMATTING                      |
|                                                                               |
|  [Tier 1: libs/FileCore/DisplayFormat.{h,cpp} — Zero Qt, Locale-Independent]  |
|    formatFileSize(uint64_t bytes, SizeUnitBase) -> "1.50 KB", "4.25 MB", ...  |
|    formatEpochMs(int64_t epochMs, TimeZoneMode) -> "2026-12-08 21:44:36"      |
|                          |                                                    |
|         +----------------+----------------+                                   |
|         v                                 v                                   |
|  [Tier 2: FileTableModel]          [Tier 3: CLI & TUI]                        |
|    Headers: "Size", "Modified"       tfm-cli (text): "1.50 KB, 2026-..."      |
|    DisplayRole: formatted text       tfm-cli (--json): raw numeric (unchanged)|
|    UserRole: raw uint64 / int64      tfm-tui detail: formatted size + date    |
|    ToolTipRole: exact bytes + UTC                                             |
|         |                                                                     |
|         v                                                                     |
|  [Tier 3: MainWindow]                                                         |
|    fileProxy_.setSortRole(Qt::UserRole)  <-- keeps 10 KB > 2 KB numeric sort  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Display vs. Sort Role Separation

```mermaid
flowchart LR
    ENTRY["ScannedEntry (sizeBytes, mtimeMs)"] --> MODEL["FileTableModel::data()"]
    MODEL -->|Qt::DisplayRole| FMT["DisplayFormat (KB/MB/GB + YYYY-MM-DD HH:MM:SS)"]
    MODEL -->|Qt::UserRole| RAW["Raw uint64 / int64"]
    FMT --> VIEW["QTableView (Rendered Cells)"]
    RAW --> PROXY["QSortFilterProxyModel (Numeric Sort)"]
    PROXY --> VIEW
```

---

## 3. Formatting Rules & Defaults

1. **File Sizes (`formatFileSize`):**
   - Units: `B`, `KB`, `MB`, `GB`, `TB`, `PB`.
   - Default base: `SizeUnitBase::Binary` (`1024` per step; `SizeUnitBase::Decimal` (`1000`) also supported via enum).
   - `< 1024 B`: integer bytes (`0 B`, `512 B`, `1023 B`).
   - `>= 1024 B`: 2 decimal places computed with pure integer arithmetic (`1.00 KB`, `1.50 KB`, `245.32 MB`, `1.20 GB`).
2. **Modification Timestamps (`formatEpochMs`):**
   - Format: `YYYY-MM-DD HH:MM:SS` (24-hour clock).
   - `epochMs <= 0`: returns `"-"`.
   - Thread-safe OS conversion: `localtime_s` / `gmtime_s` on Win32, `localtime_r` / `gmtime_r` on POSIX.
   - Default timezone: `TimeZoneMode::Local` for user-facing display; `TimeZoneMode::Utc` for deterministic tests and tooltips.

---

## 4. Deliverables & Verification

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **1** | `libs/FileCore/DisplayFormat.{h,cpp}`, `libs/FileCore/CMakeLists.txt` | `tests/FileCoreTests/TestDisplayFormat.cpp` |
| **2** | `libs/FileManagerQt/FileTableModel.cpp`, `apps/gui-qt/MainWindow.cpp` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **3** | `apps/cli/CliApp.cpp`, `apps/tui/main.cpp` | `tests/CliTuiTests/TestCliApp.cpp` |
| **4** | `docs/future_features.md` | Full CTest + static compliance scripts |
