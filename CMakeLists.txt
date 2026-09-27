cmake_minimum_required(VERSION 3.21)

project(potato LANGUAGES C VERSION 1.1.0)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE)
	set(potato_desktop_system ON)
else()
	set(potato_desktop_system OFF)
endif()
option(POTATO_BUILD_APP "Build the desktop browser (requires libdesktop, on Windows, Linux, or macOS)"
       ${potato_desktop_system})
if(POTATO_BUILD_APP AND WIN32 AND NOT MSVC)
	message(FATAL_ERROR "On Windows the browser builds with MSVC and the Windows SDK.")
elseif(POTATO_BUILD_APP AND NOT potato_desktop_system)
	message(FATAL_ERROR "The browser builds on Windows, Linux, and macOS; "
	                    "POTATO_BUILD_APP=OFF builds webvis alone.")
endif()

option(DD_SANITIZE "Instrument the application, tests and dependencies with AddressSanitizer" OFF)
if(DD_SANITIZE)
	if(MSVC)
		string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
		add_compile_options(/fsanitize=address)
		add_link_options(/INCREMENTAL:NO)
	elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
		add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
		add_link_options(-fsanitize=address,undefined)
	else()
		add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
		add_link_options(-fsanitize=address)
	endif()
endif()

if(MSVC)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

	if(NOT DD_SANITIZE)
		set(CMAKE_C_FLAGS_DEBUG "/Od /Zi /RTC1 /D_DEBUG")
	else()
		set(CMAKE_C_FLAGS_DEBUG "/Od /Zi /D_DEBUG")
	endif()
	set(CMAKE_C_FLAGS_RELEASE "/O2 /Ob2 /Oi /Ot /Oy /GT /GF /Gy /Zi /DNDEBUG")
	if(DEFINED CMAKE_C_FLAGS_RELWITHDEBINFO)
		string(REGEX REPLACE "(^| )/Ob1( |$)" "\\1/Ob2\\2"
		       CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
	endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-c.cmake")

if(POTATO_BUILD_APP)
	option(DD_SIBLINGS "Build a dependency from the sibling checkout its declaration names, where one exists" ON)
	include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake")
	dd_dependency_arguments("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-dependencies.json" libdesktop acquisition)
	FetchContent_Declare(libdesktop ${acquisition})
	FetchContent_MakeAvailable(libdesktop)
	if(NOT TARGET libdesktop::web)
		message(FATAL_ERROR "Potato requires the C17 libdesktop API. Use a C17 libdesktop checkout beside Potato "
		                    "with DD_SIBLINGS=ON, or use POTATO_BUILD_APP=OFF to build the standalone webvis engine.")
	endif()
endif()

# ── webvis ────────────────────────────────────────────────────────────────────
set(webvis_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/webvis")
set(master_css_c "${webvis_generated}/master_css.c")

add_custom_command(
	OUTPUT "${master_css_c}"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${webvis_generated}"
	COMMAND ${CMAKE_COMMAND}
	        -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/src/res/master.css
	        -DOUTPUT=${master_css_c}
	        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_master_css.cmake
	DEPENDS src/res/master.css cmake/embed_master_css.cmake
	COMMENT "Embedding the webvis user-agent stylesheet"
	VERBATIM
)

add_library(webvis STATIC
	src/wv.h
	src/wv_internal.h
	src/wv_block.c
	src/wv_box.c
	src/wv_computed.c
	src/wv_core.c
	src/wv_document.c
	src/wv_draw.c
	src/wv_element.c
	src/wv_field.c
	src/wv_flex.c
	src/wv_grid.c
	src/wv_inline.c
	src/wv_paint.c
	src/wv_style.c
	src/wv_table.c
	"${master_css_c}"
)
add_library(webvis::webvis ALIAS webvis)
dd_c_target(webvis)
target_include_directories(webvis PUBLIC
	"${CMAKE_CURRENT_SOURCE_DIR}/include"
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
)
if(NOT MSVC)
	target_link_libraries(webvis PRIVATE m)
endif()
set_target_properties(webvis PROPERTIES
	DEBUG_POSTFIX d
	INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
)

# ── potato ────────────────────────────────────────────────────────────────────
if(POTATO_BUILD_APP)
	if(WIN32)
		set(pt_text_source src/pt_text_win.c)
	elseif(APPLE)
		set(pt_text_source src/pt_text_macos.c)
	else()
		set(pt_text_source src/pt_text_linux.c)
	endif()

	set(pt_core_sources
		src/pt.h
		src/pt_agent.c
		src/pt_app.c
		src/pt_capture.c
		src/pt_host.c
		src/pt_page.c
		src/pt_svg.c
		src/pt_url.c
		src/pt_views.c
		${pt_text_source}
	)

	libdesktop_add_app(potato
		SOURCES     ${pt_core_sources} src/pt_main.c
		ICON        src/res/potato.ico
		DESCRIPTION "Potato browser"
		OUTPUT_NAME potato-64
		EMBED       src/res/test.htm src/res/FluentSystemIcons-Resizable.ttf
	)
	dd_c_target(potato)
	target_include_directories(potato PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
	target_link_libraries(potato PRIVATE webvis::webvis libdesktop::platform libdesktop::web)
	if(MSVC)
		target_link_options(potato PRIVATE
			/DEBUG
			$<$<CONFIG:Release>:/OPT:REF>
			$<$<CONFIG:Release>:/OPT:ICF>
		)
	else()
		target_link_libraries(potato PRIVATE m)
	endif()
	set_target_properties(potato PROPERTIES
		DEBUG_POSTFIX d
		RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/Exe"
		RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_SOURCE_DIR}/Exe"
		RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_SOURCE_DIR}/Exe"
		INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
	)
	if(DD_SANITIZE)
		set_target_properties(potato PROPERTIES
			RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/exe"
			RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_BINARY_DIR}/exe"
		)
	endif()
endif()

# ── Tests ─────────────────────────────────────────────────────────────────────
include(CTest)
if(BUILD_TESTING)
	if(POTATO_BUILD_APP)
		if(WIN32)
			set(wv_real_text_sources tests/wv_real_text.c tests/wv_real_text_win.c)
		elseif(APPLE)
			set(wv_real_text_sources tests/wv_real_text.c tests/wv_real_text_macos.c)
		else()
			set(wv_real_text_sources tests/wv_real_text.c tests/wv_real_text_linux.c)
		endif()
	else()
		set(wv_real_text_sources tests/wv_real_text_none.c)
	endif()

	add_executable(webvis_tests
		tests/dd_test.h
		tests/webvis_tests_main.c
		tests/wv_core_tests.c
		tests/wv_layout_tests.c
		tests/wv_real_text.h
		${wv_real_text_sources}
		tests/wv_scanner_tests.c
		tests/wv_style_tests.c
		tests/wv_test_helpers.h
	)
	dd_c_target(webvis_tests)
	target_link_libraries(webvis_tests PRIVATE webvis::webvis)
	if(POTATO_BUILD_APP)
		target_link_libraries(webvis_tests PRIVATE libdesktop::draw_native)
	endif()
	target_include_directories(webvis_tests PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/src"
		"${CMAKE_CURRENT_SOURCE_DIR}/tests"
	)
	if(NOT MSVC)
		target_link_libraries(webvis_tests PRIVATE m)
	endif()
	set_target_properties(webvis_tests PROPERTIES DEBUG_POSTFIX d)

	foreach(suite IN ITEMS core style scanner layout)
		add_test(NAME webvis-${suite}
			COMMAND webvis_tests --data "${PROJECT_SOURCE_DIR}/test-files" "${suite}.*")
		set_tests_properties(webvis-${suite} PROPERTIES LABELS "potato;webvis;headless" TIMEOUT 120)
	endforeach()
	if(DD_SANITIZE)
		# Laying out every recorded page takes about two minutes under AddressSanitizer.
		set_tests_properties(webvis-layout PROPERTIES TIMEOUT 600)
	endif()
	if(DD_SANITIZE AND POTATO_BUILD_APP AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set_tests_properties(webvis-layout PROPERTIES
			ENVIRONMENT "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/fontconfig_lsan.supp")
	endif()

	add_test(NAME dd-h COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -P ${PROJECT_SOURCE_DIR}/cmake/dd-h.cmake)
	set_tests_properties(dd-h PROPERTIES LABELS "potato;headless")

	# The test runner supplies the tally allocator; the browser uses libdesktop's sys_heap_allocator.
	add_test(NAME alloc-sites COMMAND "${CMAKE_COMMAND}" "-DROOT=${PROJECT_SOURCE_DIR}"
		"-DDIRS=src;include;tests" "-DALLOWED=tests/dd_test.h"
		-P "${PROJECT_SOURCE_DIR}/cmake/alloc-sites.cmake")
	set_tests_properties(alloc-sites PROPERTIES LABELS "potato;headless"
		PASS_REGULAR_EXPRESSION "alloc-sites: [1-9][0-9]* C files checked, none allocates outside the base")

	# The layout command without a file prints its usage and stops. The script runs from a folder of its own, with no
	# presets, so one that went on to build fails there, before it could open a window.
	if(WIN32)
		find_program(POTATO_POWERSHELL NAMES pwsh powershell)
		if(POTATO_POWERSHELL)
			configure_file(dd.ps1 "${CMAKE_CURRENT_BINARY_DIR}/dd-usage/dd.ps1" COPYONLY)
			add_test(NAME dd-layout-usage
				COMMAND "${POTATO_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
				        -File "${CMAKE_CURRENT_BINARY_DIR}/dd-usage/dd.ps1" layout)
		endif()
	else()
		configure_file(dd "${CMAKE_CURRENT_BINARY_DIR}/dd-usage/dd" COPYONLY)
		add_test(NAME dd-layout-usage COMMAND sh "${CMAKE_CURRENT_BINARY_DIR}/dd-usage/dd" layout)
	endif()
	if(TEST dd-layout-usage)
		set_tests_properties(dd-layout-usage PROPERTIES LABELS "potato;headless" TIMEOUT 60
			PASS_REGULAR_EXPRESSION "Usage: [^\n]* layout <file\\.html>" FAIL_REGULAR_EXPRESSION "[Pp]reset")
	endif()

	if(POTATO_BUILD_APP)
		set(potato_tests_res_c "${CMAKE_CURRENT_BINARY_DIR}/generated/potato_tests_res.c")
		add_custom_command(
			OUTPUT "${potato_tests_res_c}"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
			COMMAND ${CMAKE_COMMAND}
			        "-DOUTPUT=${potato_tests_res_c}"
			        "-DINPUTS=${CMAKE_CURRENT_SOURCE_DIR}/src/res/test.htm;${CMAKE_CURRENT_SOURCE_DIR}/src/res/app-icon.bmp;${CMAKE_CURRENT_SOURCE_DIR}/src/res/FluentSystemIcons-Resizable.ttf"
			        "-DNAMES=test.htm;app-icon.bmp;FluentSystemIcons-Resizable.ttf"
			        -P "${LIBDESKTOP_CMAKE_DIR}/embed_resources.cmake"
			DEPENDS src/res/test.htm src/res/app-icon.bmp src/res/FluentSystemIcons-Resizable.ttf
			        "${LIBDESKTOP_CMAKE_DIR}/embed_resources.cmake"
			COMMENT "Embedding potato_tests resources"
			VERBATIM
		)

		add_executable(potato_tests
			${pt_core_sources}
			tests/dd_test.h
			tests/potato_tests_main.c
			tests/pt_shell_tests.c
			"${potato_tests_res_c}"
		)
		dd_c_target(potato_tests)
		target_include_directories(potato_tests PRIVATE
			"${CMAKE_CURRENT_SOURCE_DIR}/src"
			"${CMAKE_CURRENT_SOURCE_DIR}/tests"
		)
		target_link_libraries(potato_tests PRIVATE webvis::webvis libdesktop::platform libdesktop::web)
		if(NOT MSVC)
			target_link_libraries(potato_tests PRIVATE m)
		endif()
		set_target_properties(potato_tests PROPERTIES DEBUG_POSTFIX d)

		add_test(NAME potato-shell
			COMMAND potato_tests --data "${PROJECT_SOURCE_DIR}/test-files")
		set_tests_properties(potato-shell PROPERTIES LABELS "potato;headless" TIMEOUT 120)

		add_test(NAME potato_selftest COMMAND potato --test-offline)
		set_tests_properties(potato_selftest PROPERTIES
			TIMEOUT 120 LABELS "potato;headless" WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

		add_test(NAME potato_network COMMAND potato --test)
		set_tests_properties(potato_network PROPERTIES
			TIMEOUT 180 LABELS network WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

		if(NOT WIN32)
			set_tests_properties(potato_selftest potato_network PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=offscreen")
		endif()

		libdesktop_add_agent_test(potato LABELS "potato;headless")
		find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
		if(Python3_Interpreter_FOUND)
			add_test(NAME potato-mcp
				COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_mcp_session.py"
				        "${LIBDESKTOP_CMAKE_DIR}/../tools" "$<TARGET_FILE:potato>")
			set_tests_properties(potato-mcp PROPERTIES LABELS "potato;headless" TIMEOUT 120)
			if(APPLE)
				set_tests_properties(potato-mcp PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
			elseif(NOT WIN32)
				set_tests_properties(potato-mcp PROPERTIES
					ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIO_DRIVER=dummy;DBUS_SESSION_BUS_ADDRESS=disabled:")
			endif()
		endif()

		if(DD_SANITIZE AND MSVC)
			get_filename_component(_dd_asan_bin "${CMAKE_C_COMPILER}" DIRECTORY)
			if(NOT EXISTS "${_dd_asan_bin}/clang_rt.asan_dynamic-x86_64.dll")
				message(FATAL_ERROR "MSVC AddressSanitizer runtime not found in ${_dd_asan_bin}")
			endif()
			get_property(_dd_tests DIRECTORY PROPERTY TESTS)
			set_tests_properties(${_dd_tests} PROPERTIES
				ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_dd_asan_bin}")
		endif()
	endif()
endif()
