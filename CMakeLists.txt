cmake_minimum_required(VERSION 3.16)
project(athrill_target_xtensa VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
include(CTest)

set(ATHRILL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../athrill" CACHE PATH "Athrill core checkout")
get_filename_component(ATHRILL_SOURCE_DIR "${ATHRILL_SOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT EXISTS "${ATHRILL_SOURCE_DIR}/src/inc/std_types.h")
  message(FATAL_ERROR "the Athrill core is required: set ATHRILL_SOURCE_DIR (${ATHRILL_SOURCE_DIR})")
endif()

add_library(athrill_xtensa_decoder STATIC
  src/cpu/decoder/xtensa_decode.c
  src/cpu/decoder/xtensa_instructions.c)
target_include_directories(athrill_xtensa_decoder PUBLIC src/cpu/decoder "${ATHRILL_SOURCE_DIR}/src/inc")
target_compile_options(athrill_xtensa_decoder PRIVATE -Wall -Wextra)

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_executable(decoder_dump test/decoder_dump.c)
  target_link_libraries(decoder_dump PRIVATE athrill_xtensa_decoder)
  set(compare "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/compare_objdump.py"
    --dump $<TARGET_FILE:decoder_dump>)
  add_test(NAME decoder-vectors COMMAND ${compare} check "${CMAKE_CURRENT_SOURCE_DIR}/test/decoder_vectors.txt")
  # With Espressif's toolchain, and with the .td files of LLVM, a little more
  set(XTENSA_OBJDUMP "" CACHE FILEPATH "xtensa-esp32s3-elf-objdump, for the test decoder-sweep")
  if(XTENSA_OBJDUMP)
    add_test(NAME decoder-sweep COMMAND ${compare} --objdump "${XTENSA_OBJDUMP}" sweep)
  endif()
  set(XTENSA_LLVM_TD_DIR "" CACHE PATH "llvm/lib/Target/Xtensa, for the test decoder-table-up-to-date")
  if(XTENSA_LLVM_TD_DIR)
    add_test(NAME decoder-table-up-to-date COMMAND "${Python3_EXECUTABLE}" -B
      "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_xtensa_instructions.py" --check "${XTENSA_LLVM_TD_DIR}")
  endif()
endif()
