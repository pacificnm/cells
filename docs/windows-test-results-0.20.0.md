# Windows test failures, 0.20.0

Tested on 1 January 2027: commit `76cf603`, on Windows 11 with MSVC 19.44, Qt 6.8.3, SQLite 3.55.0 and zlib 1.4. QtKeychain was
not installed.

The code builds without changes. The UI suite passes. The core suite runs to the end with **35 failed checks and 3,442
passed**. All 35 have one cause, which is in how the tests are built, not in the app.

## `core_tests` is compiled without `/utf-8`

`CMakeLists.txt` gives `/utf-8` to `cells_core` as a `PRIVATE` option, so `core_tests` doesn't get it. MSVC then stores
`"\u20AC"` (€) in the tests in the Windows code page instead of UTF-8, and Cells, which expects UTF-8, doesn't
recognize it. The app and `ui_tests` are not affected, because Qt adds the option for them.

| Line in `tests/core_tests.cpp` | Failures | What fails |
|---|---|---|
| 637 | 32 | The settings of a currency column with € don't survive the trip through the number format |
| 642 | 1 | -1234.5 shown in € |
| 647 | 1 | 3 values are left unconverted instead of 2 |
| 647 | 1 | `€1,200` stays as text instead of becoming 1200 |

**Confirmed:** the same test file was compiled twice outside the project, with only this option different.

| | Passed | Failed |
|---|---|---|
| Without `/utf-8` | 3,442 | 35 |
| With `/utf-8` | 3,477 | 0 |

**Possible fix:** in the `if(MSVC)` block for `core_tests` in `CMakeLists.txt`, add
`target_compile_options(core_tests PRIVATE /utf-8)`.

The first Windows results missed this, because the separate driver used for the core sections was compiled with `/utf-8`.

## Not tested

`assistantLive` needs a running Ollama server and skips itself without one.
