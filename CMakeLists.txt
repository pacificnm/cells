cmake_minimum_required(VERSION 3.21)
project(cells VERSION 0.32.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(CELLS_BUILD_APP "Build the desktop app (needs Qt 6.4 or later)" ON)

include(FetchContent)
# Runs custom functions. MIT license.
set(QJS_BUILD_LIBC OFF CACHE BOOL "" FORCE)
FetchContent_Declare(quickjs
  URL https://github.com/quickjs-ng/quickjs/archive/refs/tags/v0.18.0.tar.gz
  URL_HASH SHA256=28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd)
FetchContent_GetProperties(quickjs)
if(NOT quickjs_POPULATED)
  FetchContent_Populate(quickjs)
endif()
add_library(cells_quickjs STATIC
  ${quickjs_SOURCE_DIR}/quickjs.c ${quickjs_SOURCE_DIR}/libregexp.c
  ${quickjs_SOURCE_DIR}/libunicode.c ${quickjs_SOURCE_DIR}/dtoa.c)
target_include_directories(cells_quickjs SYSTEM PUBLIC ${quickjs_SOURCE_DIR})
set_target_properties(cells_quickjs PROPERTIES C_STANDARD 11)
if(MSVC)
  target_compile_options(cells_quickjs PRIVATE /experimental:c11atomics /w)
  target_compile_definitions(cells_quickjs PRIVATE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
else()
  target_compile_definitions(cells_quickjs PRIVATE _GNU_SOURCE)
  target_compile_options(cells_quickjs PRIVATE -w -funsigned-char)
  target_link_libraries(cells_quickjs PUBLIC m)
endif()

find_package(SQLite3 3.37 REQUIRED)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)  # unpacks Excel workbooks
find_path(SODIUM_INCLUDE_DIR sodium.h)  # encrypted columns, and sharing
find_library(SODIUM_LIBRARY NAMES sodium libsodium)
if(NOT SODIUM_INCLUDE_DIR OR NOT SODIUM_LIBRARY)
  message(FATAL_ERROR "Cells needs libsodium.\n"
    "  Debian and Ubuntu: sudo apt install libsodium-dev\n"
    "  Mac: brew install libsodium\n"
    "  Windows: vcpkg install libsodium")
endif()

add_library(cells_core STATIC
  src/core/value.cpp src/core/vault.cpp src/core/formula.cpp src/core/format.cpp src/core/sheet.cpp
  src/core/eval.cpp src/core/script.cpp src/core/storage.cpp src/core/workbook.cpp src/core/arrange.cpp src/core/coltype.cpp src/core/form.cpp src/core/chart.cpp src/core/keys.cpp src/core/report.cpp src/core/interface.cpp src/core/profile.cpp src/core/sync.cpp src/core/sharing.cpp
  src/core/fn_math.cpp src/core/fn_statistics.cpp src/core/fn_text.cpp src/core/fn_dates.cpp src/core/fn_lookup.cpp
  src/core/fn_money.cpp src/core/fn_engineering.cpp src/core/zip.cpp src/core/xlsx.cpp)
target_include_directories(cells_core PUBLIC src/core)
target_include_directories(cells_core SYSTEM PUBLIC ${SODIUM_INCLUDE_DIR})
target_link_libraries(cells_core PUBLIC cells_quickjs SQLite::SQLite3 Threads::Threads ZLIB::ZLIB ${SODIUM_LIBRARY})
if(MSVC)
  target_compile_options(cells_core PUBLIC /utf-8 PRIVATE /W4 /wd4244 /wd4267 /wd4996)  # /utf-8 also for what uses it, such as the tests
else()
  target_compile_options(cells_core PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE cells_core)
target_compile_definitions(core_tests PRIVATE CELLS_TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
if(MSVC)
  target_link_options(core_tests PRIVATE /STACK:8388608)  # as for the app
endif()
add_test(NAME core COMMAND core_tests)
add_executable(share_tests tests/share_tests.cpp)
target_link_libraries(share_tests PRIVATE cells_core)
if(MSVC)
  target_link_options(share_tests PRIVATE /STACK:8388608)
endif()
add_test(NAME share COMMAND share_tests)

if(CELLS_BUILD_APP AND EXISTS ${CMAKE_SOURCE_DIR}/src/app/main.cpp)
  add_subdirectory(src/app)
endif()

# "cpack -G DEB" in the build folder makes the Debian and Ubuntu package.
set(CPACK_PACKAGE_NAME cells)
set(CPACK_PACKAGE_VENDOR "Cells contributors")
set(CPACK_PACKAGE_CONTACT "Cells contributors <noreply@cells.invalid>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "free, open source spreadsheet")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION editors)
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "Linked sheets, column types, filters and groups, 482 built-in functions, and your own functions in JavaScript.
 Every workbook is one SQLite file, and every change is saved as you make it.")
# Written by hand because Ubuntu and Debian name the same Qt libraries differently.
string(CONCAT CPACK_DEBIAN_PACKAGE_DEPENDS
  "libc6 (>= 2.38), libstdc++6 (>= 13.1), libgcc-s1, libsqlite3-0 (>= 3.37), zlib1g, "
  "libqt6core6t64 (>= 6.4) | libqt6core6 (>= 6.4), libqt6gui6t64 (>= 6.4) | libqt6gui6 (>= 6.4), "
  "libqt6widgets6t64 (>= 6.4) | libqt6widgets6 (>= 6.4), libqt6svg6 (>= 6.4), qt6-wayland (>= 6.4), "
  "libqt6network6t64 (>= 6.4) | libqt6network6 (>= 6.4), libqt6websockets6 (>= 6.4), libsodium23, libqt6keychain1, libssl3t64 | libssl3, ca-certificates")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libsecret-1-0, gnome-keyring | kwalletmanager")
include(CPack)
