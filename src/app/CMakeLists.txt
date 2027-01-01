set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Svg Network)
find_package(Qt6Keychain QUIET)  # keeps API keys in the system's password store

add_library(cells_ui STATIC
  theme.h theme.cpp icons.h formulaedit.h formulaedit.cpp gridview.h gridview.cpp borders.h borders.cpp
  functionspanel.h functionspanel.cpp viewpanel.h viewpanel.cpp profiledialog.h profiledialog.cpp richtext.h richtext.cpp celleditors.h celleditors.cpp columndialog.h columndialog.cpp parts.h parts.cpp formview.h formview.cpp arranger.h arranger.cpp recordview.h recordview.cpp pageviews.h pageviews.cpp chartview.h chartview.cpp reportchart.h reportchart.cpp reportview.h reportview.cpp interfaceview.h interfaceview.cpp aiclient.h aiclient.cpp aitools.h aitools.cpp aischema.h aidesign.cpp aipanel.h aipanel.cpp striplabel.h mainwindow.h mainwindow.cpp res/app.qrc)
target_include_directories(cells_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cells_ui PUBLIC cells_core Qt6::Widgets Qt6::Svg Qt6::Network)
if(Qt6Keychain_FOUND)
  target_link_libraries(cells_ui PRIVATE qt6keychain)
  target_compile_definitions(cells_ui PRIVATE CELLS_KEYCHAIN)
else()
  message(STATUS "QtKeychain not found: API keys will last only until Cells closes")
endif()

add_executable(cells WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(cells PRIVATE cells_ui)
target_compile_definitions(cells PRIVATE CELLS_VERSION="${PROJECT_VERSION}")
if(MSVC)
  target_link_options(cells PRIVATE /STACK:8388608)  # deep formulas need more than 1 MB
endif()
set_target_properties(cells PROPERTIES
  MACOSX_BUNDLE_BUNDLE_NAME "Cells"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.cells.Cells"
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})

find_package(Qt6 6.4 QUIET COMPONENTS Test)
if(Qt6Test_FOUND)
  add_executable(ui_tests ${CMAKE_SOURCE_DIR}/tests/ui_tests.cpp)
  target_link_libraries(ui_tests PRIVATE cells_ui Qt6::Test)
  target_compile_definitions(ui_tests PRIVATE CELLS_TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
  if(MSVC)
    target_link_options(ui_tests PRIVATE /STACK:8388608)
  endif()
  add_test(NAME ui COMMAND ui_tests)
  set(ui_env "QT_QPA_PLATFORM=offscreen")
  if(WIN32)  # offscreen, Qt doesn't look for Windows' fonts by itself
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" fonts)
    list(APPEND ui_env "QT_QPA_FONTDIR=${fonts}")
  endif()
  set_tests_properties(ui PROPERTIES ENVIRONMENT "${ui_env}")
endif()

install(TARGETS cells BUNDLE DESTINATION . RUNTIME DESTINATION bin)
if(UNIX AND NOT APPLE)
  set(pk ${CMAKE_SOURCE_DIR}/packaging)
  install(FILES ${pk}/org.cells.Cells.desktop DESTINATION share/applications)
  install(FILES ${pk}/org.cells.Cells.svg DESTINATION share/icons/hicolor/scalable/apps)
  install(FILES ${pk}/org.cells.Cells.mime.xml DESTINATION share/mime/packages RENAME org.cells.Cells.xml)
  install(FILES ${pk}/org.cells.Cells.metainfo.xml DESTINATION share/metainfo)
  install(FILES ${pk}/copyright DESTINATION share/doc/cells)
endif()
