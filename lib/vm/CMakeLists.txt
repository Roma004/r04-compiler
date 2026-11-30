cmake_minimum_required(VERSION 3.14)

project(vm LANGUAGES CXX)

include(${CMAKE_CURRENT_SOURCE_DIR}/vm_program.cmake)

file(GLOB_RECURSE sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.cpp"
)

foreach(source IN LISTS sources)
    get_filename_component(target ${source} NAME_WE)
    vm_add_program(${target} "${source}")
endforeach()