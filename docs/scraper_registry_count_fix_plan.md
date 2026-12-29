# Plan: Fix Stale Built-In Provider Count in `ScraperRegistry.h` (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8)

Minimal documentation-sync fix for the single stale built-in scraper count found in source comments.

---

## 1. Verified Audit

| Location | Current Text | Accurate? | Action |
| :--- | :--- | :--- | :--- |
| [ScraperRegistry.h](../libs/ScraperCore/ScraperRegistry.h) (`L36`) | `Register all 24 built-in ScraperCore providers` | **No** (`ScraperRegistry.cpp` registers **32**) | Update to `Register all built-in ScraperCore providers` (count-agnostic so it cannot drift again). |
| [TestAdditionalScrapers.cpp](../tests/ScraperCoreTests/TestAdditionalScrapers.cpp) (`L464`) | `registers all 32 built-in providers` | Yes | No change needed. |
| [scraper_interface_options_plan.md](scraper_interface_options_plan.md) (`L107`) | `The 24 providers without provider-specific options` | Yes (`32 - 8 = 24`) | No change needed. |
| [scraper_settings_plan.md](scraper_settings_plan.md) (`L380`) | `remaining 24 providers return {}` | Yes (`32 - 8 = 24`) | No change needed. |

---

## 2. Verifiable Steps

1. Update the `@brief` Doxygen comment on `ScraperRegistry::registerBuiltins()` in [ScraperRegistry.h](../libs/ScraperCore/ScraperRegistry.h) from `"all 24 built-in"` to `"all built-in"`.
   - Verify: `grep -rn "24 built-in" libs/ScraperCore/` returns no matches.
2. Mark the row **Implemented** in [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md).
   - Verify: `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict docs/scraper_registry_count_fix_plan.md docs/scraper_enhancements_roadmap.md` passes with 0 errors.

No functional code, ABI, or CTest changes required.
