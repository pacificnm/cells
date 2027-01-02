# Windows build failure, 0.29.0

Tested on 1 January 2027: commit `e4a5099`, on Windows 11 with MSVC 19.44, Qt 6.8.3 (with WebSockets), SQLite 3.55.0,
zlib 1.4, libsodium 1.0.23 and QtKeychain 0.14.0.

**The app doesn't build.** 23 files fail to compile: 21 in `cells_core`, plus `core_tests.cpp` and `share_tests.cpp`.
Nothing that depends on `cells_core` could be built, so there is no `cells.exe` and no installer for this version, and none
of the tests could be run on the committed code.

| | Problem | Status |
|---|---|---|
| 1 | `src/core/share.h` hides a Windows system header | Stops the whole build |
| 2 | `FlowBox` has no `Q_OBJECT` | Stops `ui_tests`; open since 0.26.0 |
| 3 | `sharing_tests` fails | Seen only in a modified copy, see below |

## 1. `src/core/share.h` hides a Windows system header

The first errors are:

```
src\core\form.h(99): error C2146: syntax error: missing ';' before identifier 'formType'
src\core\form.h(104): error C2146: syntax error: missing ';' before identifier 'answerValue'
src\core\script.h(14): error C2923: 'std::vector': 'cells::Value' is not a valid template type argument for parameter '_Ty'
```

These lines are not at fault. Windows has its own `share.h`, and MSVC's `<xiosbase>`, which `<ios>` and `<fstream>` use,
includes `<share.h>`. `src/core` is on the include path and is searched first, so MSVC gets the Cells file instead. That
pulls in `workbook.h` and the other core headers before the types they need are declared.

**Confirmed:** a file with only `#include <fstream>` was compiled twice, with only the include path different.

| | `<share.h>` found | Result |
|---|---|---|
| With `src/core` on the include path | `src\core\share.h` | Fails |
| Without it | `ucrt\share.h` | Compiles |

**Possible fix:** rename `src/core/share.h`, for example to `sharing.h`, and change the four files that include it:
`src/core/share.cpp:1`, `src/app/gridview.h:10`, `src/app/sharenet.h:17` and `tests/share_tests.cpp:9`. With this change, in
a copy outside the project, the app compiles. No other header in `src/core` or `src/app` has the name of a system header.

## 2. `FlowBox` has no `Q_OBJECT`

`ui_tests.cpp` looks for widgets with `findChildren<FlowBox*>`, first at line 3988. Qt 6.8.3 refuses that for a class without
`Q_OBJECT`:

```
qobject.h(167): error C2338: static_assert failed: 'No Q_OBJECT in the class passed to QObject::findChildren'
```

This error is from 0.26.0 and 0.27.0. In 0.29.0 the build stops before it gets that far, but `FlowBox` is unchanged and the
tests still use it the same way.

**Possible fix:** add `Q_OBJECT` to `FlowBox` in `src/app/reportview.h:31`.

## 3. `sharing_tests` fails

**This is not a result for the committed code.** It was seen in a copy outside the project with the two fixes above, and needs
to be tested again once they are in. In that copy the core, share and UI tests passed, and `sharing_tests` failed in all 6
full runs. The failures vary from run to run.

| Line in `tests/sharing_tests.cpp` | Test | What fails | How often |
|---|---|---|---|
| 266 | `breaks` | After the host stops sharing, the guest's state is `Connecting` instead of `Over` | 6 of 10 runs of this test alone |
| 234 | `whoIsThere` | A removed guest isn't told that they "no longer have access" | Once, in a full run |
| 296 | `pages` | `e->hasFocus()` is false | In 2 full runs; 0 of 10 alone |
| Not recorded | `pages` | Access violation (`0xC0000005`) in `QWidget::hasFocus`; the tests after it don't run | Once, in a full run |

The causes are not known.
