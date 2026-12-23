cmake_minimum_required(VERSION 3.16)
project(OpenYSF VERSION 0.1.0 LANGUAGES CXX C)

if(APPLE)
    enable_language(OBJC)
endif()

option(OPENYSF_PEDANTIC_BUILD "Enable pedantic warnings during build" OFF)
set(OPENYSF_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets" CACHE PATH "Default directory of the user's YSFLIGHT files, override at runtime by --assets or env OPENYSF_ASSETS_DIR")

if (CMAKE_BUILD_TYPE STREQUAL "")
	set(CMAKE_BUILD_TYPE Debug)
endif()

if (CPM_SOURCE_CACHE STREQUAL "")
	message(WARNING "CPM_SOURCE_CACHE is empty, this will download locally all packages")
endif()

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")
set(CMAKE_BUILD_RPATH "$ORIGIN")
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# the pinned SDL2, freetype and others declare a minimum that CMake >= 4 refuses
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(CPM)
CPMAddPackage(
    NAME             mu
    GIT_REPOSITORY   https://github.com/mido3ds/mu.git
    GIT_TAG          844d57c3242a1a3663a6ba67a846276c3889ee22
    GIT_SHALLOW      TRUE
)
CPMAddPackage(
	NAME             SDL2
	GIT_REPOSITORY   https://github.com/libsdl-org/SDL.git
	GIT_TAG          release-2.24.1
	GIT_SHALLOW      TRUE
	OPTIONS
		"SDL_WAYLAND OFF"
)
CPMAddPackage(
	NAME             SDL_image
	GIT_REPOSITORY   https://github.com/libsdl-org/SDL_image.git
	GIT_TAG          release-2.6.2
	GIT_SHALLOW      TRUE
	OPTIONS
		"SUPPORT_PNG ON"
		"SUPPORT_JPG OFF"
		"SUPPORT_WEBP OFF"
		"SDL2IMAGE_INSTALL OFF"
)
CPMAddPackage(
	NAME             glm
	GIT_REPOSITORY   https://github.com/g-truc/glm.git
	GIT_TAG          0.9.9.8
	GIT_SHALLOW      TRUE
	OPTIONS
		"BUILD_STATIC_LIBS ON"
		"BUILD_SHARED_LIBS OFF"
)
CPMAddPackage(
	NAME             portable-file-dialogs
	GIT_REPOSITORY   https://github.com/samhocevar/portable-file-dialogs.git
	GIT_TAG          0.1.0
	GIT_SHALLOW      TRUE
)
CPMAddPackage(
	NAME             freetype
	GIT_REPOSITORY   https://github.com/freetype/freetype.git
	GIT_TAG          VER-2-13-2
	GIT_SHALLOW      TRUE
	OPTIONS
		"FT_DISABLE_ZLIB TRUE"
		"FT_DISABLE_BZIP2 TRUE"
		"FT_DISABLE_PNG TRUE"
		"FT_DISABLE_HARFBUZZ TRUE"
		"FT_DISABLE_BROTLI TRUE"
)

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

# glad
add_library(_glad STATIC extern/glad/src/glad.c extern/glad/include/glad/glad.h)
target_include_directories(_glad PUBLIC extern/glad/include)

# imgui
add_library(_imgui
	STATIC
		extern/imgui-1.85/backends/imgui_impl_opengl3.cpp
		extern/imgui-1.85/backends/imgui_impl_sdl.cpp
		extern/imgui-1.85/imgui.cpp
		extern/imgui-1.85/imgui_demo.cpp
		extern/imgui-1.85/imgui_draw.cpp
		extern/imgui-1.85/imgui_tables.cpp
		extern/imgui-1.85/imgui_widgets.cpp

		extern/imgui-1.85/backends/imgui_impl_opengl3.h
		extern/imgui-1.85/backends/imgui_impl_opengl3_loader.h
		extern/imgui-1.85/backends/imgui_impl_sdl.h
		extern/imgui-1.85/imconfig.h
		extern/imgui-1.85/imgui.h
		extern/imgui-1.85/imgui_internal.h
		extern/imgui-1.85/imstb_rectpack.h
		extern/imgui-1.85/imstb_textedit.h
		extern/imgui-1.85/imstb_truetype.h
)
target_include_directories(_imgui PUBLIC extern/imgui-1.85)
target_link_libraries(_imgui PRIVATE SDL2::SDL2)

# implot
add_library(_implot
	STATIC
		extern/implot-0.16/implot.h
		extern/implot-0.16/implot_internal.h
		extern/implot-0.16/implot.cpp
		extern/implot-0.16/implot_demo.cpp
		extern/implot-0.16/implot_items.cpp
)
target_include_directories(_implot PUBLIC extern/implot-0.16)
target_link_libraries(_implot PRIVATE _imgui)

# game code, everything but main(). Globbed so that adding a file doesn't touch this one
file(GLOB OPENYSF_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM OPENYSF_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
add_library(open-ysf-lib STATIC ${OPENYSF_SOURCES})

# a bad index stops a debug build, and any test, instead of reading what is there (libc++ and libstdc++, MSVC does it by itself)
target_compile_definitions(open-ysf-lib PUBLIC
	$<$<CONFIG:Debug>:_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST>
	$<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>
)

target_link_libraries(open-ysf-lib
	PUBLIC
		mido3ds::mu
		SDL2::SDL2
		SDL2_image::SDL2_image
		OpenGL::GL
		glm
		freetype
		_glad
		_imgui
		_implot
		portable_file_dialogs
		$<$<PLATFORM_ID:Windows>:dbghelp>
		$<$<PLATFORM_ID:Windows>:ws2_32>
		Threads::Threads
		${CMAKE_DL_LIBS}
)

target_compile_definitions(open-ysf-lib
	PRIVATE
		OPENYSF_ASSETS_DIR="${OPENYSF_ASSETS_DIR}"
		OPENYSF_FONT_FILE="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/zig.ttf"
	PUBLIC
		$<$<PLATFORM_ID:Windows>:UNICODE;_UNICODE>
		$<$<PLATFORM_ID:Windows>:OS_WINDOWS=1>
		$<$<PLATFORM_ID:Linux>:OS_LINUX=1>
		$<$<PLATFORM_ID:Darwin>:OS_MACOS=1>
		$<$<CXX_COMPILER_ID:Clang>:COMPILER_CLANG=1>
		$<$<CXX_COMPILER_ID:AppleClang>:COMPILER_CLANG=1>
		$<$<CXX_COMPILER_ID:AppleClang>:COMPILER_APPLE_CLANG=1>
		$<$<CXX_COMPILER_ID:GNU>:COMPILER_GNU=1>
		$<$<CXX_COMPILER_ID:MSVC>:COMPILER_MSVC=1>
		$<$<CONFIG:DEBUG>:DEBUG>
)

# open-ysf
add_executable(open-ysf src/main.cpp)
target_link_libraries(open-ysf PRIVATE open-ysf-lib)

# open-ysf-tests, run them by: ctest --test-dir build -j
file(GLOB OPENYSF_TESTS_SOURCES CONFIGURE_DEPENDS tests/*.cpp tests/*.h tests/unit/*.cpp)
add_executable(open-ysf-tests ${OPENYSF_TESTS_SOURCES})
target_link_libraries(open-ysf-tests PRIVATE open-ysf-lib)
# not src/ itself, its math.h would hide the standard one
target_include_directories(open-ysf-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(open-ysf-tests PRIVATE OPENYSF_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
target_compile_options(open-ysf-tests PRIVATE -UNDEBUG) # mu_assert() of the tests must check in a Release build too

# the executable lists its own suites, one ctest test for each
enable_testing()
add_custom_command(TARGET open-ysf-tests POST_BUILD
	COMMAND open-ysf-tests --ctest ${CMAKE_CURRENT_BINARY_DIR}/open-ysf-suites.cmake
	BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/open-ysf-suites.cmake
)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/open-ysf-ctest.cmake "include(\"${CMAKE_CURRENT_BINARY_DIR}/open-ysf-suites.cmake\" OPTIONAL)\n")
set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES ${CMAKE_CURRENT_BINARY_DIR}/open-ysf-ctest.cmake)

# end-to-end tests, each file drives the real game in its own ctest test
find_package(Python3 3.8 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
	set(E2E_SHARDS_test_assets_aircraft 4) # takes long, runs as that many tests at once
	set(E2E_SHARDS_test_assets_crash 2)
	set(E2E_SHARDS_test_assets_missions 6)
	set(E2E_SHARDS_test_assets_winning 2)
	file(GLOB E2E_FILES CONFIGURE_DEPENDS tests/e2e/test_*.py)
	foreach(E2E_FILE ${E2E_FILES})
		get_filename_component(E2E_NAME ${E2E_FILE} NAME_WE)
		set(E2E_SHARDS 1)
		if(DEFINED E2E_SHARDS_${E2E_NAME})
			set(E2E_SHARDS ${E2E_SHARDS_${E2E_NAME}})
		endif()
		math(EXPR E2E_LAST "${E2E_SHARDS} - 1")
		foreach(E2E_SHARD RANGE ${E2E_LAST})
			set(E2E_TEST e2e_${E2E_NAME})
			if(E2E_SHARDS GREATER 1)
				string(APPEND E2E_TEST _${E2E_SHARD})
			endif()
			add_test(NAME ${E2E_TEST} COMMAND ${Python3_EXECUTABLE} ${E2E_FILE})
			set_tests_properties(${E2E_TEST} PROPERTIES
				ENVIRONMENT "OPENYSF_EXE=$<TARGET_FILE:open-ysf>;OPENYSF_SHARD=${E2E_SHARD}/${E2E_SHARDS};PYTHONDONTWRITEBYTECODE=1"
				SKIP_RETURN_CODE 77
				TIMEOUT 300
			)
		endforeach()
	endforeach()
else()
	message(WARNING "no Python 3, the end-to-end tests of tests/e2e are left out")
endif()

set_property(TARGET open-ysf-lib open-ysf open-ysf-tests
	PROPERTY
		CXX_STANDARD 20
		CMAKE_CXX_STANDARD_REQUIRED YES
		CMAKE_CXX_EXTENSIONS NO
)

if (${OPENYSF_PEDANTIC_BUILD})
	# what isn't given a value is zero, that's how the code is written
	target_compile_options(open-ysf-lib
		PUBLIC
			$<$<CXX_COMPILER_ID:MSVC>:/W4>
			$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic -Wno-nested-anon-types -Wno-missing-field-initializers>
	)
	# only our own code has to be without warnings
	target_include_directories(open-ysf-lib SYSTEM PUBLIC $<TARGET_PROPERTY:mu,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
