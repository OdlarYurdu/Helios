cmake_minimum_required(VERSION 3.16)
project(helios1 VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HELIOS_BUILD_GUI "Build the ground station (needs Qt 6 Widgets)" ON)
option(HELIOS_BUILD_SIM "Build the PCU simulator (needs Qt 6 Network)" ON)

if(MSVC)
  set(HELIOS_WARNINGS /W4)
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

# --- Plant model: used by the simulator and the tests. ----------------------
add_library(helios_plant STATIC sim/plant.cpp)
target_include_directories(helios_plant PUBLIC sim)
target_link_libraries(helios_plant PUBLIC helios_core)
target_compile_options(helios_plant PRIVATE ${HELIOS_WARNINGS})

# --- Tests -------------------------------------------------------------------
enable_testing()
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
target_link_libraries(helios1-logdecode PRIVATE helios_core)
target_compile_options(helios1-logdecode PRIVATE ${HELIOS_WARNINGS})

# --- Teensy firmware: drivers and their host tests (no Arduino, no Qt) --------
add_subdirectory(firmware)

# --- Qt programs ---------------------------------------------------------------
if(HELIOS_BUILD_GUI OR HELIOS_BUILD_SIM)
  find_package(Qt6 REQUIRED COMPONENTS Core Network)
  set(CMAKE_AUTOMOC ON)
endif()

if(HELIOS_BUILD_SIM)
  add_executable(helios1-sim sim/main.cpp)
  target_link_libraries(helios1-sim PRIVATE helios_plant Qt6::Core Qt6::Network)
  target_compile_options(helios1-sim PRIVATE ${HELIOS_WARNINGS})
endif()

if(HELIOS_BUILD_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  add_executable(helios1-ground
    gui/main.cpp
    gui/Link.cpp gui/Link.h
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
endif()
