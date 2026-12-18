cmake_minimum_required(VERSION 3.21)
# The DSP core, LADSPA plugin and CLI are plain C and build with the Makefile.
# This project is the window: a Qt6/QML app in src/gui over the same C core.
project(huruverb-gui VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test)

add_library(huruverb_gui_core STATIC
  src/huruverb_dsp.c
  src/huruverb_shared.c
  src/huruverb_presets.c
  glue/glue_shared.c
  glue/glue_spectrum.c
  src/gui/verbmodel.cpp src/gui/verbmodel.h
  src/gui/theme.cpp src/gui/theme.h)
target_include_directories(huruverb_gui_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/gui ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/../huruverb/glue)
target_link_libraries(huruverb_gui_core PUBLIC Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 m)
target_compile_options(huruverb_gui_core PUBLIC -Wall -Wextra)

qt_add_executable(huruverb-gui src/gui/main.cpp)
target_link_libraries(huruverb-gui PRIVATE huruverb_gui_core)
target_compile_definitions(huruverb-gui PRIVATE HURUVERB_GUI_VERSION="${PROJECT_VERSION}")

set(qml_files Main.qml VerbCanvas.qml Knob.qml)
set(qml_sources "")
foreach(qml IN LISTS qml_files)
  set_source_files_properties(src/gui/${qml} PROPERTIES QT_RESOURCE_ALIAS ${qml})
  list(APPEND qml_sources src/gui/${qml})
endforeach()
qt_add_qml_module(huruverb-gui
  URI HuruVerb
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/qml/HuruVerb
  QML_FILES ${qml_sources})

enable_testing()
add_executable(huruverb_gui_tests tests/gui_tests.cpp)
target_link_libraries(huruverb_gui_tests PRIVATE huruverb_gui_core Qt6::Test)
target_compile_definitions(huruverb_gui_tests PRIVATE HURUVERB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME huruverb_gui_tests COMMAND huruverb_gui_tests)
set_tests_properties(huruverb_gui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(huruverb_qml_wiring_tests tests/qml_wiring_tests.cpp)
target_link_libraries(huruverb_qml_wiring_tests PRIVATE huruverb_gui_core Qt6::Test Qt6::Quick)
target_compile_definitions(huruverb_qml_wiring_tests PRIVATE HURUVERB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME huruverb_qml_wiring_tests COMMAND huruverb_qml_wiring_tests)
set_tests_properties(huruverb_qml_wiring_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
