# C2-CH592 RISC-V Toolchain File (riscv-none-embed-gcc / riscv-none-elf-gcc)
# Usage:
#   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ch592_riscv.cmake
# Or pass custom compiler directory:
#   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ch592_riscv.cmake -DRISCV_TOOLCHAIN_DIR="C:/MounRiver/.../bin"

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv32)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RISCV_TOOLCHAIN_DIR)

set(RISCV_TOOLCHAIN_DIR "${RISCV_TOOLCHAIN_DIR}" CACHE PATH "Directory containing riscv-none-embed-gcc")

set(_SEARCH_PATHS "")
if(DEFINED RISCV_TOOLCHAIN_DIR AND NOT "${RISCV_TOOLCHAIN_DIR}" STREQUAL "")
    list(APPEND _SEARCH_PATHS "${RISCV_TOOLCHAIN_DIR}")
endif()
if(DEFINED ENV{RISCV_TOOLCHAIN_DIR} AND NOT "$ENV{RISCV_TOOLCHAIN_DIR}" STREQUAL "")
    list(APPEND _SEARCH_PATHS "$ENV{RISCV_TOOLCHAIN_DIR}")
endif()

# Prefer riscv-none-embed-gcc (matches WCH LIBCH59xBLE.a), fallback to riscv-none-elf-gcc
set(_TOOLCHAIN_PREFIX "")
foreach(_prefix IN ITEMS "riscv-none-embed-" "riscv-none-elf-" "riscv-wch-elf-" "riscv32-unknown-elf-")
    find_program(_FOUND_GCC
        NAMES "${_prefix}gcc" "${_prefix}gcc.exe"
        PATHS ${_SEARCH_PATHS}
    )
    if(_FOUND_GCC)
        set(_TOOLCHAIN_PREFIX "${_prefix}")
        get_filename_component(_TOOLCHAIN_BIN_DIR "${_FOUND_GCC}" DIRECTORY)
        break()
    endif()
endforeach()

if(NOT _FOUND_GCC)
    message(FATAL_ERROR
        "RISC-V GCC toolchain not found!\n"
        "Please install xPack/WCH riscv-none-embed-gcc and add its bin/ folder to PATH,\n"
        "or pass -DRISCV_TOOLCHAIN_DIR=\"<path-to-bin>\" to CMake."
    )
endif()

message(STATUS "C2-CH592 Toolchain: ${_FOUND_GCC}")

set(CMAKE_C_COMPILER   "${_FOUND_GCC}")
set(CMAKE_ASM_COMPILER "${_FOUND_GCC}")
find_program(CMAKE_OBJCOPY NAMES "${_TOOLCHAIN_PREFIX}objcopy" "${_TOOLCHAIN_PREFIX}objcopy.exe" PATHS "${_TOOLCHAIN_BIN_DIR}" REQUIRED)
find_program(CMAKE_OBJDUMP NAMES "${_TOOLCHAIN_PREFIX}objdump" "${_TOOLCHAIN_PREFIX}objdump.exe" PATHS "${_TOOLCHAIN_BIN_DIR}" REQUIRED)
find_program(CMAKE_SIZE    NAMES "${_TOOLCHAIN_PREFIX}size"    "${_TOOLCHAIN_PREFIX}size.exe"    PATHS "${_TOOLCHAIN_BIN_DIR}" REQUIRED)
find_program(CMAKE_AR      NAMES "${_TOOLCHAIN_PREFIX}ar"      "${_TOOLCHAIN_PREFIX}ar.exe"      PATHS "${_TOOLCHAIN_BIN_DIR}" REQUIRED)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
