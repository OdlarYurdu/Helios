cmake_minimum_required(VERSION 3.16)
project(helios1 VERSION 0.10.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HELIOS_BUILD_GUI "Build the ground station (needs Qt 6 Widgets)" ON)
# libFuzzer targets for the decoders (tests/fuzz/, docs/TESTS.md). Clang only;
# everything is built with coverage and ASan/UBSan, so use its own build dir.
option(HELIOS_FUZZ "Build the libFuzzer targets (clang)" OFF)
if(HELIOS_FUZZ)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "HELIOS_FUZZ needs clang (-DCMAKE_CXX_COMPILER=clang++)")
  endif()
  add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined -g)
  add_link_options(-fsanitize=address,undefined)
endif()

if(MSVC)
  set(HELIOS_WARNINGS /W4)
  # fopen, strncpy and the like are standard C; MSVC's *_s versions are not
  # portable. strncpy fills the SD log header's fixed, zero-padded fields.
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  set(HELIOS_WARNINGS -Wall -Wextra -Wpedantic -Wshadow)
endif()

# --- Shared core: no Qt, no heap. The Teensy firmware will use it too. -------
add_library(helios_core STATIC
  common/src/channels.cpp
  common/src/io.cpp
  common/src/types.cpp
  common/src/protocol.cpp
  common/src/redlines.cpp
  common/src/limits.cpp
  common/src/sequencer.cpp
  common/src/sdlog.cpp
  common/src/pcu_runtime.cpp
  common/src/propellant.cpp
)
target_include_directories(helios_core PUBLIC common/include)
target_compile_options(helios_core PRIVATE ${HELIOS_WARNINGS} $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wconversion>)

# --- Plant model: a stand model for the automated tests only. ----------------
add_library(helios_plant STATIC tests/plant/plant.cpp)
target_include_directories(helios_plant PUBLIC tests/plant)
target_link_libraries(helios_plant PUBLIC helios_core)
target_compile_options(helios_plant PRIVATE ${HELIOS_WARNINGS})

# --- Tests -------------------------------------------------------------------
enable_testing()
# Compile-only: the core headers the firmware includes after <Arduino.h> must
# survive its bit() macro (tests/arduino_macros.cpp). Fails the build, not a test.
add_library(helios_arduino_macros OBJECT tests/arduino_macros.cpp)
target_link_libraries(helios_arduino_macros PRIVATE helios_core)
add_executable(helios_tests tests/test_main.cpp)
target_link_libraries(helios_tests PRIVATE helios_plant)
target_compile_options(helios_tests PRIVATE ${HELIOS_WARNINGS})
add_test(NAME helios_tests COMMAND helios_tests)

add_executable(helios_link_log_tests tests/test_link_log.cpp)
target_link_libraries(helios_link_log_tests PRIVATE helios_plant)
target_compile_options(helios_link_log_tests PRIVATE ${HELIOS_WARNINGS})
add_test(NAME helios_link_log_tests COMMAND helios_link_log_tests)

add_executable(helios_limits_tests tests/test_limits.cpp)
target_link_libraries(helios_limits_tests PRIVATE helios_plant)
target_compile_options(helios_limits_tests PRIVATE ${HELIOS_WARNINGS})
target_compile_definitions(helios_limits_tests PRIVATE HELIOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME helios_limits_tests COMMAND helios_limits_tests)

# --- SD log decoder (host tool, no Qt) ---------------------------------------
add_executable(helios1-logdecode tools/helios1-logdecode.cpp)
if(WIN32)
  # UTF-8 code page: paths with ə / ş / ı reach argv and fopen (see the file).
  target_sources(helios1-logdecode PRIVATE tools/helios1-logdecode.manifest)
endif()
target_link_libraries(helios1-logdecode PRIVATE helios_core)
target_compile_options(helios1-logdecode PRIVATE ${HELIOS_WARNINGS})

# --- Teensy firmware: drivers and their host tests (no Arduino, no Qt) --------
add_subdirectory(firmware)

# --- Qt programs ---------------------------------------------------------------
if(HELIOS_BUILD_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets)
  set(CMAKE_AUTOMOC ON)
  add_executable(helios1-ground
    gui/main.cpp
    gui/Link.cpp gui/Link.h
    gui/Replay.cpp gui/Replay.h
    gui/Format.cpp gui/Format.h
    gui/History.h
    gui/PlotWidget.cpp gui/PlotWidget.h
    gui/SchematicWidget.cpp gui/SchematicWidget.h
    gui/ChannelModel.cpp gui/ChannelModel.h
    gui/CommandPanel.cpp gui/CommandPanel.h
    gui/Recorder.cpp gui/Recorder.h
    gui/MainWindow.cpp gui/MainWindow.h
    gui/LimitView.cpp gui/LimitView.h
    gui/AbortPanel.cpp gui/AbortPanel.h
  )
  target_link_libraries(helios1-ground PRIVATE helios_core Qt6::Widgets Qt6::Network)
  target_compile_options(helios1-ground PRIVATE ${HELIOS_WARNINGS})
  if(WIN32)
    set_target_properties(helios1-ground PROPERTIES WIN32_EXECUTABLE ON)
  endif()

  # The console's recorder: which file each packet goes to (Qt Core only).
  add_executable(helios_recorder_tests tests/test_recorder.cpp gui/Recorder.cpp gui/Recorder.h)
  target_link_libraries(helios_recorder_tests PRIVATE helios_core Qt6::Core)
  target_compile_options(helios_recorder_tests PRIVATE ${HELIOS_WARNINGS})
  add_test(NAME helios_recorder_tests COMMAND helios_recorder_tests)

  # The console's link: heartbeat thread, and only the PCU's packets.
  add_executable(helios_console_link_tests tests/test_console_link.cpp gui/Link.cpp gui/Link.h)
  target_link_libraries(helios_console_link_tests PRIVATE helios_core Qt6::Core Qt6::Network)
  target_compile_options(helios_console_link_tests PRIVATE ${HELIOS_WARNINGS})
  add_test(NAME helios_console_link_tests COMMAND helios_console_link_tests)
  # It measures heartbeat gaps: not while other tests load the machine.
  set_tests_properties(helios_console_link_tests PROPERTIES RUN_SERIAL TRUE)

  # PCU simulator: the PCU's code with the test stand model, for trying the
  # console without hardware (docs/PCU_SIM.md). A PC tool, never firmware.
  add_executable(helios1-pcu-sim tools/pcu-sim/pcu_sim.cpp)
  target_link_libraries(helios1-pcu-sim PRIVATE helios_plant Qt6::Core Qt6::Network)
  target_compile_definitions(helios1-pcu-sim PRIVATE HELIOS_VERSION="${PROJECT_VERSION}")
  target_compile_options(helios1-pcu-sim PRIVATE ${HELIOS_WARNINGS})

  # Log viewer (docs/VIEWER.md): a recorded test, its problems and every channel
  # on zoomable plots. Reads files only: no network module, nothing is sent.
  add_library(helios_viewer_log STATIC viewer/LogData.cpp viewer/LogData.h gui/Format.cpp gui/Format.h)
  target_include_directories(helios_viewer_log PUBLIC viewer)
  target_link_libraries(helios_viewer_log PUBLIC helios_core Qt6::Core Qt6::Gui)
  target_compile_options(helios_viewer_log PRIVATE ${HELIOS_WARNINGS})
  add_executable(helios1-viewer
    viewer/main.cpp
    viewer/ViewerWindow.cpp viewer/ViewerWindow.h
    viewer/TimePlot.cpp viewer/TimePlot.h
    viewer/XYPlot.cpp viewer/XYPlot.h
    viewer/Report.cpp viewer/Report.h viewer/Presets.h
    viewer/Widgets.cpp viewer/Widgets.h
  )
  target_link_libraries(helios1-viewer PRIVATE helios_viewer_log Qt6::Widgets)
  target_compile_definitions(helios1-viewer PRIVATE HELIOS_VERSION="${PROJECT_VERSION}")
  target_compile_options(helios1-viewer PRIVATE ${HELIOS_WARNINGS})
  if(WIN32)
    set_target_properties(helios1-viewer PROPERTIES WIN32_EXECUTABLE ON)
  endif()

  # The viewer's findings on SD logs written here with the PCU's own LogWriter.
  # And the console's own readers and drawings (replay, limits, schematic, plots).
  add_executable(helios_viewer_tests tests/test_viewer_log.cpp gui/Recorder.cpp gui/Recorder.h
    viewer/TimePlot.cpp viewer/TimePlot.h
    gui/Replay.cpp gui/Replay.h gui/LimitView.cpp gui/LimitView.h
    gui/SchematicWidget.cpp gui/SchematicWidget.h gui/PlotWidget.cpp gui/PlotWidget.h)
  target_link_libraries(helios_viewer_tests PRIVATE helios_viewer_log helios_plant Qt6::Widgets)
  target_compile_options(helios_viewer_tests PRIVATE ${HELIOS_WARNINGS})
  add_test(NAME helios_viewer_tests COMMAND helios_viewer_tests)
  set_tests_properties(helios_viewer_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()

# --- libFuzzer targets (cmake -DHELIOS_FUZZ=ON) ---------------------------------
if(HELIOS_FUZZ)
  foreach(target link limits log)
    add_executable(helios_fuzz_${target} tests/fuzz/fuzz_${target}.cpp)
    target_include_directories(helios_fuzz_${target} PRIVATE tests)
    target_link_libraries(helios_fuzz_${target} PRIVATE helios_core)
    target_link_options(helios_fuzz_${target} PRIVATE -fsanitize=fuzzer)
  endforeach()
endif()
