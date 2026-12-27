cmake_minimum_required(VERSION 3.14)

project(r04-compiler LANGUAGES C CXX)

enable_testing()

include_directories(include)
include_directories(lib/ctpg/include)

# --------------- VIRTUAL MACHINE -------------------

add_subdirectory(lib/vm)

# programs for the vm64_16 runtime
include(${PROJECT_SOURCE_DIR}/lib/vm/vm_program.cmake)

# ------------------- CPPTRACE ----------------------

include(FetchContent)
FetchContent_Declare(
  cpptrace
  GIT_REPOSITORY https://github.com/jeremy-rifkin/cpptrace.git
  GIT_TAG        v1.0.4 # <HASH or TAG>
)
FetchContent_MakeAvailable(cpptrace)

# ------------------- CATCH2 ----------------------

find_package(Catch2 REQUIRED)

# -------------------- CTPG -----------------------

add_library(ctpg INTERFACE)
target_include_directories(ctpg INTERFACE
    ${PROJECT_SOURCE_DIR}/lib/ctpg/include)
add_library(ctpg::ctpg ALIAS ctpg)

set(CTPG_GENERATOR_TEMPLATE
    "${PROJECT_SOURCE_DIR}/lib/ctpg/cmake/ctpg-generator-main.cpp.in"
    CACHE INTERNAL "")

include(${PROJECT_SOURCE_DIR}/lib/ctpg/cmake/ctpg-parser-table.cmake)

file(GLOB_RECURSE SRC_FILES "${PROJECT_SOURCE_DIR}/src/**/*.cpp")
add_library(frontend_parser STATIC ${SRC_FILES})
target_compile_options(
    frontend_parser PUBLIC
    "-DCTPG_TABLE_DATA=frontend_parser_table"
    --coverage
)

target_include_directories(frontend_parser PUBLIC
    ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(frontend_parser PUBLIC ctpg::ctpg)
target_link_libraries(frontend_parser PUBLIC cpptrace::cpptrace)
target_compile_options(frontend_parser PRIVATE "-std=c++20")
target_link_options(frontend_parser PUBLIC --coverage)

ctpg_add_parser_table(
    TARGET          frontend_parser_table
    HEADER          ${PROJECT_SOURCE_DIR}/include/frontend/parser/context.hpp
    TABLE           frontend::parser::get_parse_table
    SYMBOL          frontend_parser_table
    LINK_LIBRARIES  frontend_parser
)

# ----------------- ECXECUTABLE ---------------------

set(TOOLS_TESTS tools_tests)
set(COMPILER parser)

file(GLOB_RECURSE TEST_FILES "${PROJECT_SOURCE_DIR}/tests/tools/*.cpp")

add_executable(${TOOLS_TESTS} ${TEST_FILES})
target_link_libraries(${TOOLS_TESTS} PRIVATE Catch2::Catch2WithMain)
target_link_libraries(${TOOLS_TESTS} PRIVATE cpptrace::cpptrace)
target_compile_options(${TOOLS_TESTS} PRIVATE --coverage)
target_compile_options(${TOOLS_TESTS} PRIVATE "-std=c++20")
target_link_options(${TOOLS_TESTS} PRIVATE --coverage)
add_test(NAME ${TOOLS_TESTS} COMMAND ${TOOLS_TESTS})

add_executable(${COMPILER} parse.cpp)
target_link_libraries(${COMPILER} PRIVATE frontend_parser)
target_link_libraries(${COMPILER} PRIVATE frontend_parser_table)
target_link_libraries(${COMPILER} PRIVATE cpptrace::cpptrace)
target_compile_options(${COMPILER} PRIVATE "-std=c++20")
add_dependencies(${COMPILER} frontend_parser_table)

# compile commands
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE INTERNAL "")
set(cmp_cmd_file "compile_commands.json")
if (EXISTS ${CMAKE_CURRENT_BINARY_DIR}/${cmp_cmd_file})
    configure_file(${CMAKE_CURRENT_BINARY_DIR}/${cmp_cmd_file}
                   ${CMAKE_CURRENT_SOURCE_DIR}/${cmp_cmd_file}
                   COPYONLY)
endif()

set(COMPILIER_TESTS_SCRIPT "${PROJECT_SOURCE_DIR}/tests/frontend/run_tests.py")

# ------------------ COMMANDS ----------------------

add_custom_target(test-tools
    COMMAND ${TOOLS_TESTS}
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "run tests for tools library"
    DEPENDS ${TOOLS_TESTS}
)

add_custom_target(test-syntax
    COMMAND python ${COMPILIER_TESTS_SCRIPT}
        --compiler ${COMPILER}
        --mode syntax
        --tests-dir ${PROJECT_SOURCE_DIR}/tests/frontend/inputs
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "run tests for parsing language syntax"
    DEPENDS ${COMPILER}
)

add_custom_target(test-semantic
    COMMAND python ${COMPILIER_TESTS_SCRIPT}
        --compiler ${COMPILER}
        --tests-dir ${PROJECT_SOURCE_DIR}/tests/frontend/inputs
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "run tests for parsing language syntax and semantic"
    DEPENDS ${COMPILER}
)

# ------------------ TARGET PROGRAMS ----------------

# Every program from tests/frontend/inputs/pass/compile is compiled by the
# compiler into a source for the vm64_16 runtime, built as a program for that
# runtime and run; what it prints is checked against tests/frontend/outputs.

set(TARGET_PROGRAMS_DIR
    ${PROJECT_SOURCE_DIR}/tests/frontend/inputs/pass/compile)
set(TARGET_PROGRAM_BUILD_DIR ${CMAKE_BINARY_DIR}/targets)

file(GLOB TARGET_PROGRAMS CONFIGURE_DEPENDS "${TARGET_PROGRAMS_DIR}/*.r04" ${COMPILER})

set(TARGET_PROGRAM_TARGETS "")
foreach(source IN LISTS TARGET_PROGRAMS)
    get_filename_component(name ${source} NAME_WE)

    # keep the intermediate dumps the compiler writes next to the generated
    # source instead of the build directory
    set(work_dir "${TARGET_PROGRAM_BUILD_DIR}/${name}")
    file(MAKE_DIRECTORY ${work_dir})
    set(generated "${work_dir}/target.cpp")

    add_custom_command(
        OUTPUT ${generated}
        COMMAND $<TARGET_FILE:${COMPILER}>
            --target ${source}
            -I ${PROJECT_SOURCE_DIR}/lib/r04/include
            -o ${generated}
        DEPENDS ${COMPILER} ${source}
        WORKING_DIRECTORY ${work_dir}
        COMMENT "generating a target program from ${name}.r04"
        VERBATIM
    )

    vm_add_program(program_${name} ${generated})
    add_dependencies(program_${name} ${COMPILER})
    list(APPEND TARGET_PROGRAM_TARGETS program_${name})
endforeach()

add_custom_target(compile-programs
    DEPENDS ${TARGET_PROGRAM_TARGETS}
    COMMENT "build the programs from tests/frontend/inputs/pass/compile"
)

add_custom_target(test-compile
    COMMAND python ${COMPILIER_TESTS_SCRIPT}
        --compiler ${COMPILER}
        --mode compile
        --optimize
        --tests-dir ${PROJECT_SOURCE_DIR}/tests/frontend/inputs
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "run the programs from tests/frontend/inputs/pass/compile"
    DEPENDS ${COMPILER}
)

# coverage
find_program(GCOVR gcovr)
if(GCOVR)
    set(COVERAGE_DIR "${CMAKE_BINARY_DIR}/coverage")
    set(COVERAGE_HTML "${COVERAGE_DIR}/html")

    add_custom_target(coverage
        COMMAND rm -rf ${COVERAGE_DIR}
        COMMAND find ${CMAKE_BINARY_DIR} -name '*.gcda' -delete
        COMMAND mkdir -p ${COVERAGE_HTML}
        COMMAND ${TOOLS_TESTS}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${COVERAGE_DIR}
        COMMAND ${GCOVR} --html --html-details -o ${COVERAGE_HTML}/index.html
            --root=${PROJECT_SOURCE_DIR}
            --filter="${PROJECT_SOURCE_DIR}/src/"
            --filter="${PROJECT_SOURCE_DIR}/include/"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Generating coverage report with gcovr"
        DEPENDS ${TOOLS_TESTS}
    )

    # Открыть в браузере
    if(CMAKE_HOST_UNIX)
        add_custom_target(show-coverage
            COMMAND xdg-open ${COVERAGE_HTML}/index.html
            DEPENDS coverage
        )
    endif()
else()
    message(WARNING "gcovr not found")
endif()
