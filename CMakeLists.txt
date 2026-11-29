cmake_minimum_required(VERSION 3.25)
project(sd_nes_libretro LANGUAGES C)

if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Use Clang with LLD (LLVM-MinGW on Windows).")
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_C_FLAGS_DEBUG "-O0 -g" CACHE STRING "Debug C flags" FORCE)
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG" CACHE STRING "Release C flags" FORCE)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
                    -Wshadow -Wstrict-prototypes -Werror)
add_link_options(-fuse-ld=lld)

option(SDNES_SANITIZE "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(SDNES_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(sdnes_core STATIC
    src/core/apu.c
    src/core/bus.c
    src/core/cartridge.c
    src/core/controller.c
    src/core/cpu.c
    src/core/cpu_alu.c
    src/core/cpu_opcode.c
    src/core/dmc.c
    src/core/ram.c
    src/core/reset.c
    src/core/rp2a03.c)
target_include_directories(sdnes_core PUBLIC src/core)
set_target_properties(sdnes_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

include(CTest)
if(BUILD_TESTING)
    add_executable(cartridge_test tests/cartridge_test.c)
    target_link_libraries(cartridge_test PRIVATE sdnes_core)
    add_test(NAME cartridge COMMAND cartridge_test)
    add_executable(board_parts_test tests/board_parts_test.c)
    target_link_libraries(board_parts_test PRIVATE sdnes_core)
    add_test(NAME board_parts COMMAND board_parts_test)
    add_executable(cpu_test tests/cpu_test.c)
    target_link_libraries(cpu_test PRIVATE sdnes_core)
    add_test(NAME cpu_cycles COMMAND cpu_test)
    add_executable(apu_test tests/apu_test.c)
    target_link_libraries(apu_test PRIVATE sdnes_core)
    add_test(NAME apu_timing COMMAND apu_test)
    add_executable(dma_test tests/dma_test.c)
    target_link_libraries(dma_test PRIVATE sdnes_core)
    add_test(NAME dma_timing COMMAND dma_test)
    add_executable(cpu_vectors tests/cpu_vectors.c)
    target_link_libraries(cpu_vectors PRIVATE sdnes_core)
endif()
