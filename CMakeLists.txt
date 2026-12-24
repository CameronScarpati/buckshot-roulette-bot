cmake_minimum_required(VERSION 3.16)
project(buckshot_roulette_bot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Warning flags, carried by an interface target so that they apply to this
# project's code and not to anything fetched into the build.
option(WARNINGS_AS_ERRORS "Turn warnings into errors" OFF)

add_library(bsr_warnings INTERFACE)
if(MSVC)
    # MSVC rejects the GCC and Clang flags below, so it gets its own set and
    # keeps its default Release optimization (/O2).
    target_compile_options(bsr_warnings INTERFACE /W4 /permissive-)
    if(WARNINGS_AS_ERRORS)
        target_compile_options(bsr_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(bsr_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wconversion
        -Wsign-conversion
        -Wnon-virtual-dtor
        -Woverloaded-virtual
    )
    if(WARNINGS_AS_ERRORS)
        target_compile_options(bsr_warnings INTERFACE -Werror)
    endif()

    # Release optimization flags
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
endif()

include_directories(.)

# ---------------------------------------------------------------------------
# Engine and solver: rules as pure functions, an exact solver over them, and a
# text notation for positions. No input, no output, no global state.
# ---------------------------------------------------------------------------
add_library(bsr_core STATIC
    engine/Items.cpp
    engine/Tube.cpp
    engine/State.cpp
    engine/Rules.cpp
    engine/Config.cpp
    engine/Notation.cpp
    engine/Dealer.cpp
    engine/Position.cpp
    engine/Table.cpp
    solver/Solver.cpp
)
target_include_directories(bsr_core PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(bsr_core PUBLIC bsr_warnings)

# Position advisor: enter any position, get every move ranked by win probability.
add_executable(advisor cli/advisor.cpp)
target_link_libraries(advisor PRIVATE bsr_core bsr_warnings)

# Play a round against the solver.
add_executable(play cli/play.cpp)
target_link_libraries(play PRIVATE bsr_core bsr_warnings)

# The engine compiled to WebAssembly for the web page. Emscripten builds only.
if(EMSCRIPTEN)
    add_subdirectory(web)
endif()

# ---------------------------------------------------------------------------
# Tests. On by default: a test suite nobody runs is not a test suite, and the
# README's build instructions used to fail because this defaulted to OFF.
# ---------------------------------------------------------------------------
option(BUILD_TESTS "Build unit tests" ON)

if(BUILD_TESTS)
    enable_testing()

    include(FetchContent)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.14.0
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    include(GoogleTest)

    file(GLOB TEST_SOURCES tests/*.cpp)

    if(TEST_SOURCES)
        add_executable(tests ${TEST_SOURCES})
        target_link_libraries(tests PRIVATE bsr_core bsr_warnings GTest::gtest_main)
        # Some tests run the advisor itself to check its command line.
        target_compile_definitions(tests PRIVATE BSR_ADVISOR_PATH="$<TARGET_FILE:advisor>")
        # Others hold the solver to the independent one in tools/oracle.
        target_compile_definitions(tests PRIVATE
            BSR_ORACLE_DIR="${CMAKE_SOURCE_DIR}/tools/oracle"
            BSR_ORACLE_SCRIPT="${CMAKE_SOURCE_DIR}/tests/oracle_answers.py")
        add_dependencies(tests advisor)
        gtest_discover_tests(tests)
    endif()
endif()
