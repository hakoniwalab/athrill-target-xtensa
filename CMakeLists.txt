cmake_minimum_required(VERSION 3.16)
project(athrill_target_xtensa VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
include(GNUInstallDirs)
include(CTest)
find_package(Threads REQUIRED)

# The Athrill core, next to this checkout
set(ATHRILL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../athrill" CACHE PATH "Athrill core checkout")
get_filename_component(ATHRILL_SOURCE_DIR "${ATHRILL_SOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
# Several machines in one process (athrill3 --machine), and the library for athrill3 --machine --cpu
set(ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE ON)
set(ATHRILL_TARGET_SUPPORTS_POLL_FAST_FORWARD ON)
set(ATHRILL_TARGET_HAS_INITIAL_MPU_MAP ON)
if(ATHRILL_ENABLE_MULTI_INSTANCE)
  set(ATHRILL_TARGET_HAS_CONSOLE_INPUT ON)	# athrill3 --test types on the console
  add_compile_definitions(ATHRILL_TARGET_HAS_STATE)	# --save and --restore
endif()
set(ATHRILL_ADDRESS_WIDTH 32 CACHE STRING "Athrill bus address width" FORCE)
include("${ATHRILL_SOURCE_DIR}/cmake/AthrillCore.cmake")
set(ATHRILL_TARGET_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

# The models of the chip's peripherals, next to this checkout
set(ATHRILL_DEVICE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../athrill-device" CACHE PATH "hakoniwalab/athrill-device checkout")
get_filename_component(ATHRILL_DEVICE_DIR "${ATHRILL_DEVICE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT EXISTS "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb")
  message(FATAL_ERROR "An athrill-device with the ESP32-S3 is required: set ATHRILL_DEVICE_DIR (${ATHRILL_DEVICE_DIR})")
endif()
set(XTENSA_TESTING ${BUILD_TESTING})
set(BUILD_TESTING OFF)	# its own tests run in its own checkout
if(XTENSA_TESTING AND ATHRILL_ENABLE_MULTI_INSTANCE AND NOT DEFINED ATHRILL_DEVICE_BUILD_BUS)
  set(ATHRILL_DEVICE_BUILD_BUS ON)	# test/bluetooth
endif()
add_subdirectory("${ATHRILL_DEVICE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/athrill-device")
set(BUILD_TESTING ${XTENSA_TESTING})

add_library(athrill_xtensa_config INTERFACE)
target_compile_definitions(athrill_xtensa_config INTERFACE
    CPUEMU_CLOCK_BUG_FIX SEARCH_REGION_OPTIMIZE DISABLE_BUS_ACCESS_LOG
    OPTIMIZE_USE_ONLY_1CPU MINIMUM_DEVICE_CONFIG DISABLE_DEVICE_VDEV DISABLE_CAN)
if(ATHRILL_DEVICE_ENABLE_TICK_SKIP)
  target_compile_definitions(athrill_xtensa_config INTERFACE XTENSA_DEVICE_TICK_SKIP)
endif()
target_link_libraries(athrill_xtensa_config INTERFACE Threads::Threads m ${CMAKE_DL_LIBS})
if(WIN32)
  target_link_libraries(athrill_xtensa_config INTERFACE ws2_32)
endif()

set(XTENSA_INCLUDES
    "${ATHRILL_SRC_DIR}" "${ATHRILL_SRC_DIR}/lib/dwarf"
    "${ATHRILL_SRC_DIR}/cpu" "${ATHRILL_SRC_DIR}/device/mpu"
    "${ATHRILL_SRC_DIR}/debugger/interaction" "${ATHRILL_SRC_DIR}/debugger/interaction/inc"
    "${ATHRILL_SRC_DIR}/debugger/executor" "${ATHRILL_SRC_DIR}/main"
    "${ATHRILL_TARGET_SOURCE_DIR}/cpu" "${ATHRILL_TARGET_SOURCE_DIR}/cpu/config"
    "${ATHRILL_TARGET_SOURCE_DIR}/cpu/decoder" "${ATHRILL_TARGET_SOURCE_DIR}/cpu/exec"
    "${ATHRILL_TARGET_SOURCE_DIR}/device" "${ATHRILL_DEVICE_DIR}/include"
    "${ATHRILL_TARGET_SOURCE_DIR}/cpu/jit"
    "${ATHRILL_TARGET_SOURCE_DIR}/debugger/interaction/inc")
function(xtensa_target name)
  athrill_apply_common_settings(${name})
  target_include_directories(${name} PRIVATE ${XTENSA_INCLUDES})
  target_include_directories(${name} SYSTEM PRIVATE "${ATHRILL_SRC_DIR}/bus")
  target_link_libraries(${name} PRIVATE athrill_xtensa_config)
endfunction()

add_library(athrill_main STATIC ${ATHRILL_MAIN_SOURCES})
xtensa_target(athrill_main)
target_link_libraries(athrill_main PUBLIC ${ATHRILL_HAKONIWA_LIBRARIES})

add_library(athrill_cui STATIC ${ATHRILL_CUI_SOURCES})
target_include_directories(athrill_cui PRIVATE "${ATHRILL_SRC_DIR}/debugger/executor/concrete_executor/target")
xtensa_target(athrill_cui)

set(XTENSA_CPU_SOURCES
  src/cpu/config/cpu_config.c
  src/cpu/decoder/xtensa_decode.c
  src/cpu/decoder/xtensa_instructions.c
  src/cpu/exec/xtensa_batch.c
  src/cpu/exec/xtensa_boolean.c
  src/cpu/exec/xtensa_branch.c
  src/cpu/exec/xtensa_exec.c
  src/cpu/exec/xtensa_integer.c
  src/cpu/exec/xtensa_exception.c
  src/cpu/exec/xtensa_float.c
  src/cpu/exec/xtensa_fpu.c
  src/cpu/exec/xtensa_load_store.c
  src/cpu/exec/xtensa_mac16.c
  src/cpu/exec/xtensa_memory.c
  src/cpu/exec/xtensa_system.c
  src/cpu/exec/xtensa_window.c
  src/cpu/xtensa_state.c)
if(ATHRILL_ENABLE_JIT)
  list(APPEND XTENSA_CPU_SOURCES src/cpu/jit/xtensa_jit.c src/cpu/jit/xtensa_jit_emit.c)
endif()
add_library(athrill_xtensa_cpu STATIC ${XTENSA_CPU_SOURCES} ${ATHRILL_JIT_SOURCES} "${ATHRILL_SRC_DIR}/lib/dbg_log.c")
xtensa_target(athrill_xtensa_cpu)

set(XTENSA_DEVICE_SOURCES
  src/device/xtensa_cpu_clock.c
  src/device/device.c
  src/device/device_tree.c
  src/device/esp32s3.c
  src/device/esp32s3_bluetooth.c
  src/device/esp32s3_memory.c
  src/device/target_host.c)
add_library(athrill_xtensa_device STATIC ${ATHRILL_DEVICE_COMMON_SOURCES} ${ATHRILL_DEVICE_THREAD_SOURCES}
  ${XTENSA_DEVICE_SOURCES}
  src/debugger/executor/concrete_executor/dbg_target_cpu.c
  src/debugger/executor/concrete_executor/dbg_target_serial.c)
target_include_directories(athrill_xtensa_device PRIVATE
  "${ATHRILL_SRC_DIR}/device/peripheral/target" "${ATHRILL_SRC_DIR}/device/peripheral/serial/fifo"
  "${ATHRILL_APL_DIR}/include")
xtensa_target(athrill_xtensa_device)
target_link_libraries(athrill_xtensa_device PRIVATE athrill_xtensa_cpu athrill_device)
set_source_files_properties(${XTENSA_CPU_SOURCES} ${XTENSA_DEVICE_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")

add_library(athrill_bus STATIC ${ATHRILL_BUS_SOURCES})
xtensa_target(athrill_bus)
add_library(athrill_loader STATIC ${ATHRILL_LOADER_SOURCES})
xtensa_target(athrill_loader)
add_library(athrill_mpu STATIC ${ATHRILL_MPU_SOURCES} src/cpu/config/mpu_config.c)
target_include_directories(athrill_mpu PRIVATE "${ATHRILL_SRC_DIR}/device/peripheral/serial/fifo" "${ATHRILL_SRC_DIR}/lib/dwarf/data_type")
xtensa_target(athrill_mpu)
add_library(athrill_std STATIC ${ATHRILL_STD_COMMON_SOURCES} ${ATHRILL_STD_POSIX_SOURCES})
xtensa_target(athrill_std)

add_executable(athrill3 "${ATHRILL_MAIN_ENTRY_SOURCE}")
xtensa_target(athrill3)
set(XTENSA_EXECUTABLE_LIBRARIES athrill_main athrill_cui athrill_xtensa_cpu
  athrill_xtensa_device athrill_bus athrill_loader athrill_mpu athrill_std athrill_xtensa_config)
target_link_libraries(athrill3 PRIVATE ${XTENSA_EXECUTABLE_LIBRARIES})
if(ATHRILL_HAKONIWA_RPATH)
  set_target_properties(athrill3 PROPERTIES BUILD_RPATH "${ATHRILL_HAKONIWA_RPATH}" INSTALL_RPATH "${ATHRILL_HAKONIWA_RPATH}")
endif()
install(TARGETS athrill3 RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(ATHRILL_BUILD_CPU_MODULE)
  athrill_add_cpu_module(athrill-cpu-xtensa ${XTENSA_EXECUTABLE_LIBRARIES})
  xtensa_target(athrill-cpu-xtensa)
endif()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME programs COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/test_programs.py"
    $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb")
  if(ATHRILL_ENABLE_MULTI_INSTANCE)
    set_tests_properties(programs PROPERTIES ENVIRONMENT "ATHRILL_TEST_MACHINES=1")
  endif()

  # A setting for what was not built says so.
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/faster.txt" "DEVICE_CONFIG_DEVICE_TREE ${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb\n"
    "DEVICE_CPU_FREQ 240\nDEVICE_CONFIG_XTENSA_JIT 1\nDEVICE_CONFIG_DEVICE_TICK_SKIP 1\nDEVICE_CONFIG_POLL_FAST_FORWARD 1\n")
  foreach(setting ATHRILL_ENABLE_JIT ATHRILL_DEVICE_ENABLE_TICK_SKIP ATHRILL_ENABLE_POLL_FAST_FORWARD)
    add_test(NAME not-built-${setting} COMMAND athrill3 -c1 -m "${CMAKE_CURRENT_SOURCE_DIR}/test/board/memory.txt"
      -d "${CMAKE_CURRENT_BINARY_DIR}/faster.txt" -t 1000 "${CMAKE_CURRENT_SOURCE_DIR}/test/board/board.elf")
    if(${setting})
      set_tests_properties(not-built-${setting} PROPERTIES FAIL_REGULAR_EXPRESSION "built without -D${setting}=ON" PASS_REGULAR_EXPRESSION "EXIT for timeout")
    else()
      set_tests_properties(not-built-${setting} PROPERTIES PASS_REGULAR_EXPRESSION "built without -D${setting}=ON")
    endif()
  endforeach()

  add_test(NAME batches COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/test_batches.py"
    $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb")
  set(bluetooth_args $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb")
  if(ATHRILL_ENABLE_JIT)
    list(APPEND bluetooth_args jit)
  endif()
  if(ATHRILL_ENABLE_POLL_FAST_FORWARD)
    list(APPEND bluetooth_args poll)
  endif()
  if(ATHRILL_ENABLE_MULTI_INSTANCE)
    list(APPEND bluetooth_args snapshot)
  endif()
  add_test(NAME bluetooth COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/bluetooth/run.py"
    ${bluetooth_args})
  if(ATHRILL_ENABLE_MULTI_INSTANCE AND TARGET athrill_device_bus)
    set(bus_args $<TARGET_FILE:athrill3> $<TARGET_FILE:athrill_device_bus>)
    if(ATHRILL_ENABLE_JIT)
      list(APPEND bus_args jit)
    endif()
    add_test(NAME bluetooth-bus COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/bluetooth/bus.py"
      ${bus_args})
  elseif(ATHRILL_ENABLE_MULTI_INSTANCE)
    message(WARNING "bluetooth-bus is NOT registered: configure with -DATHRILL_DEVICE_BUILD_BUS=ON")
  endif()
  if(ATHRILL_ENABLE_POLL_FAST_FORWARD)
    set(poll_args $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb")
    if(ATHRILL_ENABLE_JIT)
      list(APPEND poll_args jit)
    endif()
    add_test(NAME poll COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/poll/run.py" ${poll_args})
    add_test(NAME batches-poll COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/test_batches.py"
      ${poll_args} poll)
  endif()
  if(ATHRILL_ENABLE_JIT)
    add_test(NAME batches-jit COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/test_batches.py"
      $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb" jit)
    add_executable(jit_diff_test test/jit_diff_test.c src/device/esp32s3_memory.c src/device/xtensa_cpu_clock.c)
    xtensa_target(jit_diff_test)
    target_compile_options(jit_diff_test PRIVATE -Wall -Wextra)
    target_link_libraries(jit_diff_test PRIVATE athrill_xtensa_cpu)
    add_test(NAME jit-diff COMMAND jit_diff_test)
    set_tests_properties(jit-diff PROPERTIES TIMEOUT 20)
  endif()

  # With the ROM, which is not part of this repository: README.md
  set(XTENSA_ESP32S3_ROM "" CACHE FILEPATH "esp32s3_rev0_rom.elf, for the test boot")
  set(XTENSA_ATOMVM_FLASH "" CACHE FILEPATH "AtomVM with hello_world.avm, for the test boot")
  if(XTENSA_ESP32S3_ROM)
    add_test(NAME boot COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/test_boot.py"
      $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb" "${XTENSA_ESP32S3_ROM}"
      ${XTENSA_ATOMVM_FLASH})
    if(XTENSA_ATOMVM_FLASH)
      set(wifi "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test/wifi/wifi.py" $<TARGET_FILE:athrill3>
        "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3-wifi.dtb" "${XTENSA_ESP32S3_ROM}" "${XTENSA_ATOMVM_FLASH}")
      add_test(NAME wifi COMMAND ${wifi} run)
      set_tests_properties(wifi PROPERTIES TIMEOUT 600 PROCESSORS 3)  # three simulators
      foreach(name other-name password)
        add_test(NAME wifi-${name} COMMAND ${wifi} ${name})
        set_tests_properties(wifi-${name} PROPERTIES TIMEOUT 600)
      endforeach()
      if(ATHRILL_ENABLE_MULTI_INSTANCE)
        foreach(part RANGE 7)  # two of the sixteen moments in each
          add_test(NAME snapshot-wifi-${part} COMMAND ${wifi} snapshot-${part})
          set_tests_properties(snapshot-wifi-${part} PROPERTIES TIMEOUT 600)
        endforeach()
      endif()
    endif()
  endif()

  if(ATHRILL_ENABLE_MULTI_INSTANCE)
    set(snapshot "${CMAKE_CURRENT_SOURCE_DIR}/test/snapshot")
    if(ATHRILL_ENABLE_POLL_FAST_FORWARD)
      add_test(NAME snapshot-poll COMMAND "${Python3_EXECUTABLE}" -B "${snapshot}/run.py"
        $<TARGET_FILE:athrill3> poll 1 $<$<BOOL:${ATHRILL_ENABLE_JIT}>:jit>)
    endif()
    if(ATHRILL_ENABLE_JIT)
      # The manifest identifies the device settings. Run the interpreter with
      # the same settings, using device startup compiled without the JIT.
      add_executable(snapshot_interpreter "${ATHRILL_MAIN_ENTRY_SOURCE}" src/device/device.c)
      xtensa_target(snapshot_interpreter)
      target_compile_options(snapshot_interpreter PRIVATE -UATHRILL_ENABLE_JIT)
      target_link_libraries(snapshot_interpreter PRIVATE ${XTENSA_EXECUTABLE_LIBRARIES})
      target_include_directories(snapshot_interpreter PRIVATE "${ATHRILL_SRC_DIR}/device/peripheral/target")
    endif()
    foreach(skip 0 1)
      foreach(run cores core1 reset lines clock parts two-machines)
        add_test(NAME snapshot-${run}-skip-${skip} COMMAND "${Python3_EXECUTABLE}" -B "${snapshot}/run.py"
          $<TARGET_FILE:athrill3> ${run} ${skip})
        if(ATHRILL_ENABLE_JIT AND skip EQUAL 1)
          add_test(NAME snapshot-jit-${run} COMMAND "${Python3_EXECUTABLE}" -B "${snapshot}/run.py"
            $<TARGET_FILE:athrill3> ${run} ${skip} jit $<TARGET_FILE:snapshot_interpreter>)
        endif()
      endforeach()
      if(XTENSA_ESP32S3_ROM AND XTENSA_ATOMVM_FLASH)
        add_test(NAME snapshot-atomvm-skip-${skip} COMMAND "${Python3_EXECUTABLE}" -B "${snapshot}/atomvm.py"
          $<TARGET_FILE:athrill3> "${ATHRILL_DEVICE_DIR}/boards/esp32s3/esp32s3.dtb" "${XTENSA_ESP32S3_ROM}"
          "${XTENSA_ATOMVM_FLASH}" ${skip})
      endif()
    endforeach()

    # Every member of the state is saved, or docs/state-not-saved.txt says why not.
    get_target_property(state_includes athrill_xtensa_device INCLUDE_DIRECTORIES)
    get_target_property(state_defines athrill_xtensa_config INTERFACE_COMPILE_DEFINITIONS)
    list(APPEND state_defines ATHRILL_TARGET_HAS_STATE ATHRILL_ENABLE_MULTI_INSTANCE
      ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE ATHRILL_ENABLE_POLL_FAST_FORWARD ATHRILL_ADDRESS_WIDTH=32)
    list(TRANSFORM state_includes PREPEND "-I")
    list(TRANSFORM state_defines PREPEND "-D")
    set(state_fields "${ATHRILL_DEVICE_DIR}/tools/state_fields.py" --spec "${CMAKE_CURRENT_SOURCE_DIR}/docs"
      ${state_includes} ${state_defines}
      --root xtensa_state.c xtensa_core_state TargetCoreType,CpuRegisterType
      --root device.c target_cpu_state XtensaDeviceState,XtensaCpuClock
      --root esp32s3_intmtx.c athrill_esp32s3_intmtx_fields AthrillEsp32s3Intmtx
      --root esp32s3_core1.c athrill_esp32s3_core1_fields AthrillEsp32s3Core1
      "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/xtensa_state.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/device/device.c"
      "${ATHRILL_DEVICE_DIR}/src/esp32s3_intmtx.c" "${ATHRILL_DEVICE_DIR}/src/esp32s3_core1.c")
    add_test(NAME state-fields COMMAND "${Python3_EXECUTABLE}" -B ${state_fields})
    add_test(NAME state-fields-mutations COMMAND "${Python3_EXECUTABLE}" -B "${snapshot}/test_state_fields.py"
      ${state_fields})
    set_tests_properties(state-fields state-fields-mutations PROPERTIES SKIP_RETURN_CODE 77)
  endif()

  add_executable(cpu_clock_test test/cpu_clock_test.c src/device/xtensa_cpu_clock.c)
  target_include_directories(cpu_clock_test PRIVATE src/device "${ATHRILL_SRC_DIR}/inc")
  add_test(NAME cpu-clock COMMAND cpu_clock_test)

  add_executable(decoder_dump test/decoder_dump.c src/cpu/decoder/xtensa_decode.c
    src/cpu/decoder/xtensa_instructions.c)
  target_include_directories(decoder_dump PRIVATE src/cpu/decoder "${ATHRILL_SRC_DIR}/inc")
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
