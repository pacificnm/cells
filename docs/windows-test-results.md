# Windows test results

Tested on 1 January 2027: Cells 0.19.1, commit `e71005d`, the first build on Windows.

**Cells does not compile with MSVC as committed.** One line needs a change (issue 1). With that change made
temporarily, the app builds, starts and responds. Neither test suite runs to the end as built. Issues 2 to 7 come
from the tests, or how they are built and run, not from faults found in the app.

The temporary change has been undone, and nothing below has been fixed.

## Setup

| | |
|---|---|
| System | Windows 11 Pro, x64 |
| Compiler | Visual Studio Build Tools 2022, MSVC 19.44 |
| Qt | 6.8.3, msvc2022_64 |
| Libraries | SQLite 3.55.0 and zlib 1.4, from vcpkg |
| Build | Ninja, Release |
| Not installed | QtKeychain, so storing API keys was not tested |

## Results

| Run | Result |
|---|---|
| Core tests, as built | Crash (stack overflow) with no results printed |
| Core tests, each section alone with an 8 MB stack | 20 of 22 sections pass. 3,364 checks passed and 1 failed, and `excel` stopped partway |
| UI tests, full suite | Crash in `groupRows`, in the same place in 3 of 3 runs |
| UI tests, each test alone | 61 of 66 pass |
| UI tests, full suite without `filterRows` | Runs to the end in about 60 seconds. 4 tests fail |

The core sections were run with a small separate driver that is not part of the project. UI tests used Qt's `offscreen`
platform, as CTest does, unless noted.

`assistantLive` skips itself when `CELLS_OLLAMA` isn't set, so the assistant was not tested against a live model.

## Issues

### 1. The app does not compile with MSVC

`src/app/aiclient.cpp`, line 434: error C2445, "result type of conditional expression is ambiguous". The two sides of
`? "{}" : json.toUtf8()` have different types, and MSVC won't choose between them.

Writing `QByteArray("{}")` on the left compiles. All the results here are from a build with that change.

### 2. Core tests overflow the stack

`core_tests` exits with 0xC00000FD. `src/app/CMakeLists.txt` gives `cells` an 8 MB stack on MSVC, but `core_tests` gets
the Windows default of 1 MB. This hides every other core result.

Possible fix: give `core_tests` the same `/STACK` option. `ui_tests` doesn't have it either, though no stack overflow
was seen there.

### 3. Core section `excel` stops partway

`tests/core_tests.cpp`, line 540, deletes `imported2.cells` while the workbook `w` still has it open. Windows
refuses, and the exception ends the run after 74 passing checks. The rest of the section has not been run on Windows.

Possible fix: close the workbook before deleting its file.

### 4. Core section `profiles`: 1 of 29 checks fails

`tests/core_tests.cpp`, line 1045, checks that other users have no permissions on `profile.db`. Windows doesn't use
owner, group and other permissions, so the call in `src/core/profile.cpp`, line 93, does not restrict access there. Who can
read the file depends on the permissions of its folder.

To decide: skip this check on Windows, or set Windows permissions on the file.

### 5. UI test `filterRows` fails, and then `groupRows` crashes

`tests/ui_tests.cpp`, line 509: the rows are `all` instead of `1 3 4 9`.

The test expects the click on the value list to return only after the menu closes. Here it returns at once, with the
menu still open. In a copy of the test that waits 300 ms after the click, the filter shows the right rows and the test passes.

The crash in `groupRows` follows from this. `filterRows` ends with a timer still waiting. The timer goes off during
`groupRows` and uses a button that has been deleted. Logging in a copy of the test showed this, and when the timer
skipped the deleted button, `groupRows` passed.

Possible fix: wait for the expected rows instead of checking immediately.

### 6. UI test `preferencesWindow` fails

`tests/ui_tests.cpp`, line 2066, expects the folder as `C:/Users/...`. The app shows `C:\Users\...`, which is
right for Windows. The dark theme failure at line 2070 follows, because the test stops before it presses Save.

Possible fix: compare with `QDir::toNativeSeparators(first)`.

### 7. Three UI layout tests fail only offscreen

| Test | Line in `tests/ui_tests.cpp` |
|---|---|
| `messagesBesideMenus` | 1827 |
| `formLooks` | 2641 |
| `interfaceLooks` | 2982 |

The offscreen platform finds no fonts at all on this machine: it looks in Qt's `lib/fonts` folder, which doesn't exist.
Text is then measured about twice as wide as it should be (338 pixels instead of 163 for one sample), so the layouts don't fit.

All three pass offscreen with `QT_QPA_FONTDIR=C:/Windows/Fonts`, and also with `QT_QPA_PLATFORM=windows`.

Possible fix: set `QT_QPA_FONTDIR` for the `ui` test on Windows.

## Suggested order

1. Issue 1, so that the app builds.
2. Issues 2, 3 and 5, which stop the suites from finishing.
3. Issues 4, 6 and 7, which are small.

After issue 3 is fixed, run the core tests again: the unrun part of `excel` may show more.

## Running the tests

In the x64 Native Tools Command Prompt for VS 2022, in the project folder, once the app builds:

    set PATH=C:\Qt\6.8.3\msvc2022_64\bin;%PATH%
    set QT_PLUGIN_PATH=C:\Qt\6.8.3\msvc2022_64\plugins
    ctest --test-dir build -j 2 --output-on-failure

One UI test alone, with its results in a file:

    set QT_QPA_PLATFORM=offscreen
    set QT_QPA_FONTDIR=C:/Windows/Fonts
    build\src\app\ui_tests.exe filterRows -o result.txt,txt

Run only one copy of `ui_tests` at a time, because copies share a drafts folder.
