# HELIOS 1 firmware: the Arduino-free parts, built on the PC for tests.
# The Teensy build itself uses PlatformIO (firmware/platformio.ini).
#
# Every firmware/drivers/*.cpp goes into helios_fw, and every
# firmware/test/test_*.cpp becomes its own test. Add files, not CMake lines.

file(GLOB HELIOS_FW_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/drivers/*.cpp)
if(NOT HELIOS_FW_SOURCES)
  return()
endif()
add_library(helios_fw STATIC ${HELIOS_FW_SOURCES})
target_include_directories(helios_fw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/hal ${CMAKE_CURRENT_SOURCE_DIR}/drivers)
target_link_libraries(helios_fw PUBLIC helios_core)
target_compile_options(helios_fw PRIVATE ${HELIOS_WARNINGS} $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wconversion>)

file(GLOB HELIOS_FW_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_*.cpp)
foreach(test_src ${HELIOS_FW_TESTS})
  get_filename_component(test_name ${test_src} NAME_WE)
  add_executable(fw_${test_name} ${test_src})
  target_include_directories(fw_${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/test)
  # helios_plant: the stand model from tests/plant/, for closed-loop driver tests.
  target_link_libraries(fw_${test_name} PRIVATE helios_fw helios_plant)
  target_compile_options(fw_${test_name} PRIVATE ${HELIOS_WARNINGS})
  add_test(NAME fw_${test_name} COMMAND fw_${test_name})
endforeach()
