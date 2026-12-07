# Building programs for the vm64_16 virtual machine.
#
# A program of the vm64_16 runtime is an ordinary C++ file: it includes
# <vm/vm64_16.hpp>, places its initialized data and its instructions into the
# sections the header defines and does not use any part of the C++ runtime
# except the ones that do not touch the memory image. Such a file is therefore
# built like any other executable, but with the header on the include path and
# with the linker script that lays the image out.
#
#   include(vm_program.cmake)
#   vm_add_program(<target> <source.cpp>)

# Paths the programs are built against. They are resolved here, at include
# time, because inside a function CMAKE_CURRENT_LIST_DIR points at the
# directory of the caller. Both variables are set in the scope which includes
# this file and are therefore visible to the directories below it, so the file
# has to be included at the top of the directory tree that builds programs.
set(VM_INCLUDE_DIR "${CMAKE_CURRENT_LIST_DIR}/include")
set(VM_LINKER_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/linker/linker.ld")

# vm_add_program(<target> <source>)
#
# Adds an executable built from `source` for the virtual machine. `source` may
# be a file the build generates.
#
# A program of the machine is a few instructions in .vm.data and .vm.text plus
# the interpreter of the machine, which the header defines inline. It is
# therefore built for size and stripped: with debug information, which is
# emitted for every template the standard headers instantiate, such a program
# is about 1.5 MiB instead of a few tens of kilobytes.
function(vm_add_program target source)
    add_executable(${target} "${source}")
    target_include_directories(${target} PRIVATE "${VM_INCLUDE_DIR}")
    target_compile_options(${target} PRIVATE
        "-std=gnu++20"
        "-Os"
        "-ffunction-sections"
        "-fdata-sections"
    )
    target_link_options(${target} PRIVATE
        "-Wl,-T,${VM_LINKER_SCRIPT}"
        "-Wl,--gc-sections"
        "-Wl,-z,noseparate-code"
        "-Wl,--build-id=none"
        "-s"
    )
endfunction()
