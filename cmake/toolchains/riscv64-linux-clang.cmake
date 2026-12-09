#
# Cross-compilation toolchain for RISCV64 using Clang
#
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR riscv64)

set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET riscv64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET riscv64-linux-gnu)
# Assembly files are assembled by the same clang driver, which needs the target
# as well; without it the host x86 assembler rejects every RISC-V mnemonic.
set(CMAKE_ASM_COMPILER_TARGET riscv64-linux-gnu)

# Enable Zihintpause extension for pause instruction
set(CMAKE_C_FLAGS_INIT "-march=rv64gc_zihintpause")
set(CMAKE_CXX_FLAGS_INIT "-march=rv64gc_zihintpause")
set(CMAKE_ASM_FLAGS_INIT "-march=rv64gc_zihintpause")

set(CMAKE_CROSSCOMPILING_EMULATOR "qemu-riscv64-static;-L;/usr/riscv64-linux-gnu")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
