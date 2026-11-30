cmake_minimum_required(VERSION 3.25)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SDNES_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
project(sd_nes_libretro VERSION ${SDNES_VERSION} LANGUAGES C)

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
    src/core/board.c
    src/core/bus.c
    src/core/cartridge.c
    src/core/controller.c
    src/core/cpu.c
    src/core/cpu_alu.c
    src/core/cpu_opcode.c
    src/core/dmc.c
    src/core/mmc1.c
    src/core/mmc3.c
    src/core/ppu.c
    src/core/ppu_background.c
    src/core/ppu_port.c
    src/core/ppu_sprites.c
    src/core/ram.c
    src/core/reset.c
    src/core/rp2a03.c)
target_include_directories(sdnes_core PUBLIC src/core)
set_target_properties(sdnes_core PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

add_library(sdnes_av STATIC src/presentation/audio.c src/presentation/palette.c)
target_include_directories(sdnes_av PUBLIC src/presentation)
target_link_libraries(sdnes_av PUBLIC sdnes_core)
target_compile_options(sdnes_av PRIVATE -ffp-contract=off)
set_target_properties(sdnes_av PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
if(NOT WIN32)
    target_link_libraries(sdnes_av PRIVATE m)
endif()

add_library(sd_nes_libretro SHARED src/libretro/core.c src/libretro/state.c)
target_compile_definitions(sd_nes_libretro PRIVATE SDNES_VERSION="${PROJECT_VERSION}")
target_include_directories(sd_nes_libretro SYSTEM PRIVATE third_party/libretro)
target_link_libraries(sd_nes_libretro PRIVATE sdnes_av)
set_target_properties(sd_nes_libretro PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)

option(SDNES_BUILD_BENCHMARKS "Build the headless motherboard benchmark" OFF)
if(SDNES_BUILD_BENCHMARKS)
    add_executable(core_benchmark benchmarks/core_benchmark.c tests/nrom_fixture.c)
    target_include_directories(core_benchmark PRIVATE tests)
    target_link_libraries(core_benchmark PRIVATE sdnes_core)
endif()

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
    add_executable(ppu_test tests/ppu_test.c)
    target_link_libraries(ppu_test PRIVATE sdnes_core)
    add_test(NAME ppu_timing COMMAND ppu_test)
    add_executable(cpu_vectors tests/cpu_vectors.c)
    target_link_libraries(cpu_vectors PRIVATE sdnes_core)
    add_executable(board_probe tests/board_probe.c tests/nrom_fixture.c)
    target_link_libraries(board_probe PRIVATE sdnes_core)
    add_executable(rom_validation tests/rom_validation.c tests/nrom_fixture.c)
    target_link_libraries(rom_validation PRIVATE sdnes_core)
    add_executable(av_probe tests/av_probe.c tests/nrom_fixture.c)
    target_link_libraries(av_probe PRIVATE sdnes_av)
    add_executable(libretro_host tests/libretro_host.c)
    target_include_directories(libretro_host SYSTEM PRIVATE third_party/libretro)
    target_link_libraries(libretro_host PRIVATE ${CMAKE_DL_LIBS})
    add_dependencies(libretro_host sd_nes_libretro)
    add_test(NAME libretro_abi COMMAND libretro_host $<TARGET_FILE:sd_nes_libretro>)
endif()
