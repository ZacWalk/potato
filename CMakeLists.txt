cmake_minimum_required(VERSION 3.21)

project(potato LANGUAGES CXX VERSION 1.0.0)

# libdesktop, which the browser runs on, has a Windows backend, built with MSVC against the Windows SDK, and a Linux
# one. libwebvis needs neither and builds wherever there is a C++20 compiler.
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE)
    set(potato_desktop_system ON)
else()
    set(potato_desktop_system OFF)
endif()
option(POTATO_BUILD_APP "Build the desktop browser (requires libdesktop, on Windows, Linux, or macOS)" ${potato_desktop_system})
if(POTATO_BUILD_APP AND WIN32 AND NOT MSVC)
    message(FATAL_ERROR "On Windows the browser builds with MSVC and the Windows SDK.")
elseif(POTATO_BUILD_APP AND NOT potato_desktop_system)
    message(FATAL_ERROR "The browser builds on Windows, Linux, and macOS; "
                        "POTATO_BUILD_APP=OFF builds libwebvis alone.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # Statically linked CRT, so the executable runs with no redistributable. Set
    # before the platform layer is pulled in, so it is built the same way.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    # Both configurations carry debug information; Release keeps the optimisation
    # settings the performance notes in AGENTS.md were measured against.
    set(CMAKE_CXX_FLAGS_DEBUG "/Od /Zi /RTC1 /D_DEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /Ob2 /Oi /Ot /Oy /GT /GF /Gy /fp:fast /Zi /DNDEBUG")
    foreach(_lang IN ITEMS C CXX)
        if(DEFINED CMAKE_${_lang}_FLAGS_RELWITHDEBINFO)
            string(REGEX REPLACE "(^| )/Ob1( |$)" "\\1/Ob2\\2"
                CMAKE_${_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_lang}_FLAGS_RELWITHDEBINFO}")
        endif()
    endforeach()
else()
    # Debug checks what MSVC's debug library checks, an index past the end among them, in libdesktop too.
    add_compile_definitions($<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>)
endif()

# libdesktop is pinned in cmake/dd-dependencies.json. A sibling checkout, ../libdesktop, is built in its place when
# there is one, so a local edit there reaches this build at once; CI and a fresh clone build the pin. Only the
# browser needs it: libwebvis alone fetches nothing.
if(POTATO_BUILD_APP)
    option(DD_SIBLINGS "Build a dependency from the sibling checkout its declaration names, where one exists" ON)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake")
    dd_dependency_arguments("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-dependencies.json" libdesktop acquisition)
    FetchContent_Declare(libdesktop ${acquisition})
    FetchContent_MakeAvailable(libdesktop)
endif()

# ── libwebvis ────────────────────────────────────────────────────────────────
# A standalone HTML/CSS layout and rendering engine. It deliberately does NOT
# link libdesktop: everything platform-specific reaches it through the
# device_context and host interfaces in src/libwebvis/webvis.h.

# The user-agent stylesheet is compiled into the library so consumers need not
# ship a data file alongside it.
set(webvis_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/webvis")
set(master_css_cpp "${webvis_generated}/master_css.cpp")

add_custom_command(
    OUTPUT "${master_css_cpp}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${webvis_generated}"
    COMMAND ${CMAKE_COMMAND}
            -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/src/libwebvis/res/master.css
            -DOUTPUT=${master_css_cpp}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_master_css.cmake
    DEPENDS src/libwebvis/res/master.css cmake/embed_master_css.cmake
    COMMENT "Embedding the libwebvis user-agent stylesheet"
    VERBATIM
)

add_library(webvis STATIC
    src/libwebvis/computed_style.cpp
    src/libwebvis/core.cpp
    src/libwebvis/display_list.cpp
    src/libwebvis/document.cpp
    src/libwebvis/element.cpp
    src/libwebvis/layout_block.cpp
    src/libwebvis/layout_box.cpp
    src/libwebvis/layout_flex.cpp
    src/libwebvis/layout_grid.cpp
    src/libwebvis/layout_inline.cpp
    src/libwebvis/layout_table.cpp
    src/libwebvis/paint.cpp
    src/libwebvis/style.cpp
    "${master_css_cpp}"
)

add_library(webvis::webvis ALIAS webvis)

target_include_directories(webvis PUBLIC src/libwebvis)
if(MSVC)
    target_compile_options(webvis PRIVATE /W4 /sdl /MP /EHsc)
else()
    target_compile_options(webvis PRIVATE -Wall -Wextra)
endif()
target_precompile_headers(webvis PRIVATE src/libwebvis/pch.h)

set_target_properties(webvis PROPERTIES
    DEBUG_POSTFIX d
    INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
)

# ── potato ───────────────────────────────────────────────────────────────────
# The browser: window, toolbar, navigation history, and the libdesktop backed
# implementations of the libwebvis device_context and host interfaces.

if(POTATO_BUILD_APP)
libdesktop_add_app(potato
    SOURCES
        src/potato/main.cpp
        src/potato/capture.cpp
        src/potato/webvis_host.cpp
    ICON        src/potato/res/potato.ico
    DESCRIPTION "Potato browser"
    OUTPUT_NAME potato-64
    EMBED
        src/potato/res/test.htm
        src/potato/res/FluentSystemIcons-Resizable.ttf
)

target_include_directories(potato PRIVATE src/potato)

target_link_libraries(potato PRIVATE webvis::webvis libdesktop::ui)

if(MSVC)
    target_compile_definitions(potato PRIVATE _WINSOCK_DEPRECATED_NO_WARNINGS)

    target_compile_options(potato PRIVATE /W4 /sdl /MP /EHsc)

    target_link_options(potato PRIVATE
        /DEBUG
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
    )
else()
    target_compile_options(potato PRIVATE -Wall -Wextra)
endif()

set_target_properties(potato PROPERTIES
    DEBUG_POSTFIX d
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/Exe"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/Exe"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/Exe"
    INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
)

target_precompile_headers(potato PRIVATE src/potato/pch.h)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(webvis_portable_tests tests/portable.cpp)
    target_link_libraries(webvis_portable_tests PRIVATE webvis::webvis)
    target_compile_options(webvis_portable_tests PRIVATE "$<IF:$<CXX_COMPILER_ID:MSVC>,/W4;/EHsc,-Wall;-Wextra>")
    add_test(NAME webvis_portable COMMAND webvis_portable_tests)
    set_tests_properties(webvis_portable PROPERTIES TIMEOUT 30 LABELS "potato;webvis;headless")
    if(POTATO_BUILD_APP)
    add_executable(potato_tests tests/smoke.cpp)
    target_compile_options(potato_tests PRIVATE "$<IF:$<CXX_COMPILER_ID:MSVC>,/W4;/EHsc,-Wall;-Wextra>")
    add_test(NAME potato_unit COMMAND potato_tests)
    set_tests_properties(potato_unit PROPERTIES TIMEOUT 30 LABELS "potato;headless")

    add_test(NAME potato_selftest COMMAND potato --test-offline)
    set_tests_properties(potato_selftest PROPERTIES
        TIMEOUT 120 LABELS "potato;headless" WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

    # The full self-test also fetches live pages, so it is labelled for the
    # network rather than with the offline suite above.
    add_test(NAME potato_network COMMAND potato --test)
    set_tests_properties(potato_network PROPERTIES
        TIMEOUT 180 LABELS network WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

    if(NOT WIN32)
        # Should a test reach SDL's video, its driver is the one without a screen: no test opens a window.
        set_tests_properties(potato_selftest potato_network PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=offscreen")
    endif()

    # An agent's session, as libdesktop's agent mode serves one: the window out of sight, its controls, commands and
    # a screenshot.
    libdesktop_add_agent_test(potato LABELS "potato;headless")
    find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME potato-mcp
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_mcp_session.py"
                    "${libdesktop_SOURCE_DIR}/tools" "$<TARGET_FILE:potato>")
        set_tests_properties(potato-mcp PROPERTIES LABELS "potato;headless" TIMEOUT 120)
        if(NOT WIN32)
            set_tests_properties(potato-mcp PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=offscreen")
        endif()
    endif()
    endif()
endif()
