cmake_minimum_required(VERSION 3.24)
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

if(EMSCRIPTEN)
	# glslang is built without exceptions, and emcc would give it another longjmp that doesn't go with them
	add_compile_options(-fwasm-exceptions -sSUPPORT_LONGJMP=wasm)
	add_link_options(-fwasm-exceptions -sSUPPORT_LONGJMP=wasm -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=8MB -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2)
	set(OPENYSF_SHADERS_FLAGS --web)
	set(OPENYSF_LINK_FOR_NODE -sNODERAWFS -sEXIT_RUNTIME) # a program of the command line, with the files of this computer
	set(OPENYSF_LINK_FOR_PAGE -sFORCE_FILESYSTEM -sEXPORTED_RUNTIME_METHODS=ENV,FS,ccall)
endif()

# Tests are whole flights, without this all of them together take 7 times as long. Take it out to see every variable in a debugger.
if(NOT MSVC)
	add_compile_options($<$<CONFIG:Debug>:-O2>) # libraries too
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# the pinned freetype, glm and others declare a minimum that CMake >= 4 refuses
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(CPM)
CPMAddPackage(
    NAME             mu
    GIT_REPOSITORY   https://github.com/mido3ds/mu.git
    GIT_TAG          844d57c3242a1a3663a6ba67a846276c3889ee22
    GIT_SHALLOW      TRUE
)
CPMAddPackage(
	NAME             SDL3
	GIT_REPOSITORY   https://github.com/libsdl-org/SDL.git
	GIT_TAG          release-3.4.22
	GIT_SHALLOW      TRUE
	OPTIONS
		"SDL_STATIC ON"
		"SDL_SHARED OFF"
		"SDL_TEST_LIBRARY OFF"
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

find_package(Threads REQUIRED)

# what compiles the shaders, the game doesn't need it when it runs
CPMAddPackage(
	NAME             glslang
	GIT_REPOSITORY   https://github.com/KhronosGroup/glslang.git
	GIT_TAG          vulkan-sdk-1.4.370.0
	GIT_SHALLOW      TRUE
	OPTIONS
		"ENABLE_OPT OFF"
		"ENABLE_HLSL OFF"
		"ENABLE_GLSLANG_BINARIES OFF"
		"GLSLANG_TESTS OFF"
		"GLSLANG_ENABLE_INSTALL OFF"
)
CPMAddPackage(
	NAME             SPIRV-Cross
	GIT_REPOSITORY   https://github.com/KhronosGroup/SPIRV-Cross.git
	GIT_TAG          vulkan-sdk-1.4.370.0
	GIT_SHALLOW      TRUE
	OPTIONS
		"SPIRV_CROSS_CLI OFF"
		"SPIRV_CROSS_ENABLE_TESTS OFF"
		"SPIRV_CROSS_ENABLE_HLSL OFF"
		"SPIRV_CROSS_ENABLE_CPP OFF"
		"SPIRV_CROSS_ENABLE_REFLECT OFF"
		"SPIRV_CROSS_ENABLE_UTIL OFF"
		"SPIRV_CROSS_ENABLE_C_API OFF"
		"SPIRV_CROSS_SKIP_INSTALL ON"
)
add_executable(open-ysf-shaders tools/shaders/main.cpp)
target_link_libraries(open-ysf-shaders PRIVATE glslang SPIRV glslang-default-resource-limits spirv-cross-msl)
target_link_options(open-ysf-shaders PRIVATE ${OPENYSF_LINK_FOR_NODE})
set_target_properties(open-ysf-shaders PROPERTIES CXX_STANDARD 20)

file(GLOB OPENYSF_SHADERS CONFIGURE_DEPENDS src/shaders/*.vert src/shaders/*.frag)
file(GLOB OPENYSF_SHADER_HEADERS CONFIGURE_DEPENDS src/shaders/*.glsl src/shaders/*.h)
set(OPENYSF_SHADERS_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${OPENYSF_SHADERS_DIR})
add_custom_command(
	OUTPUT ${OPENYSF_SHADERS_DIR}/shaders.gen.h
	COMMAND open-ysf-shaders ${OPENYSF_SHADERS_FLAGS} ${OPENYSF_SHADERS_DIR}/shaders.gen.h ${OPENYSF_SHADERS}
	DEPENDS open-ysf-shaders ${OPENYSF_SHADERS} ${OPENYSF_SHADER_HEADERS}
)

# imgui, has no CMakeLists.txt
CPMAddPackage(
	NAME             imgui
	GIT_REPOSITORY   https://github.com/ocornut/imgui.git
	GIT_TAG          v1.93.1
	GIT_SHALLOW      TRUE
	DOWNLOAD_ONLY    YES
)
add_library(_imgui
	STATIC
		${imgui_SOURCE_DIR}/backends/$<IF:$<BOOL:${EMSCRIPTEN}>,imgui_impl_opengl3.cpp,imgui_impl_sdlgpu3.cpp>
		${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
		${imgui_SOURCE_DIR}/imgui.cpp
		${imgui_SOURCE_DIR}/imgui_demo.cpp
		${imgui_SOURCE_DIR}/imgui_draw.cpp
		${imgui_SOURCE_DIR}/imgui_tables.cpp
		${imgui_SOURCE_DIR}/imgui_widgets.cpp
)
target_include_directories(_imgui PUBLIC ${imgui_SOURCE_DIR})
target_link_libraries(_imgui PUBLIC SDL3::SDL3)
target_compile_definitions(_imgui PRIVATE $<$<BOOL:${EMSCRIPTEN}>:IMGUI_IMPL_OPENGL_ES3>)

# implot, neither
CPMAddPackage(
	NAME             implot
	GIT_REPOSITORY   https://github.com/epezent/implot.git
	GIT_TAG          v1.1
	GIT_SHALLOW      TRUE
	DOWNLOAD_ONLY    YES
)
add_library(_implot
	STATIC
		${implot_SOURCE_DIR}/implot.cpp
		${implot_SOURCE_DIR}/implot_items.cpp
)
target_include_directories(_implot PUBLIC ${implot_SOURCE_DIR})
target_link_libraries(_implot PUBLIC _imgui)
set_target_properties(_imgui _implot PROPERTIES CXX_STANDARD 20)

# game code, everything but main(). Globbed so that adding a file doesn't touch this one
file(GLOB OPENYSF_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM OPENYSF_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
if(EMSCRIPTEN)
	list(REMOVE_ITEM OPENYSF_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu.cpp)
else()
	list(REMOVE_ITEM OPENYSF_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/web.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu_webgl.cpp)
endif()
add_library(open-ysf-lib STATIC ${OPENYSF_SOURCES} ${OPENYSF_SHADERS_DIR}/shaders.gen.h)
target_include_directories(open-ysf-lib PRIVATE ${OPENYSF_SHADERS_DIR})

# a bad index stops a debug build, and any test, instead of reading what is there (libc++ and libstdc++, MSVC does it by itself)
target_compile_definitions(open-ysf-lib PUBLIC
	$<$<CONFIG:Debug>:_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST>
	$<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>
)

target_link_libraries(open-ysf-lib
	PUBLIC
		mido3ds::mu
		SDL3::SDL3
		glm
		freetype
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
		OPENYSF_FONT_FILE="${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf"
		OPENYSF_REALISM_DIR="${CMAKE_CURRENT_SOURCE_DIR}/realism"
		OPENYSF_MAPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/maps"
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

# open-ysf.html and what it loads: the program, and a pack of the user's YSFLIGHT files, which must never get into git
if(EMSCRIPTEN)
	if(NOT IS_DIRECTORY ${OPENYSF_ASSETS_DIR}/aircraft)
		message(FATAL_ERROR "no YSFLIGHT files in '${OPENYSF_ASSETS_DIR}', set -DOPENYSF_ASSETS_DIR=<dir>")
	endif()
	set(FONT ${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf)
	set(REALISM ${CMAKE_CURRENT_SOURCE_DIR}/realism)
	target_link_options(open-ysf PRIVATE ${OPENYSF_LINK_FOR_PAGE} -lidbfs.js -sEXIT_RUNTIME "SHELL:--embed-file ${FONT}@${FONT}" "SHELL:--embed-file ${REALISM}@${REALISM}")
	file(GLOB REALISM_FILES CONFIGURE_DEPENDS ${REALISM}/aircraft/*.dat)
	set_target_properties(open-ysf PROPERTIES LINK_DEPENDS "${REALISM_FILES}")

	find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
	set(PAGE_DIR ${CMAKE_BINARY_DIR}/bin/${CMAKE_BUILD_TYPE})
	set(WEB_COMPRESS ${CMAKE_CROSSCOMPILING_EMULATOR} ${CMAKE_CURRENT_SOURCE_DIR}/tools/web_compress.js) # by the node of Emscripten
	set(MAPS ${CMAKE_CURRENT_SOURCE_DIR}/maps)
	file(GLOB_RECURSE USER_FILES CONFIGURE_DEPENDS ${OPENYSF_ASSETS_DIR}/* ${MAPS}/*)
	file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/assets.txt CONTENT "${USER_FILES}") # changes when one is gone, too
	add_custom_command(
		OUTPUT ${PAGE_DIR}/open-ysf.data ${PAGE_DIR}/open-ysf-assets.js
		COMMAND ${Python3_EXECUTABLE} ${EMSCRIPTEN_ROOT_PATH}/tools/file_packager.py ${PAGE_DIR}/open-ysf.data
			--preload ${OPENYSF_ASSETS_DIR}@/assets ${MAPS}@${MAPS} --exclude *.exe *.dll */document */plugin
			--js-output=${PAGE_DIR}/open-ysf-assets.js --no-node --quiet
		COMMAND ${WEB_COMPRESS} ${PAGE_DIR}/open-ysf.data ${PAGE_DIR}/open-ysf-assets.js
		DEPENDS ${USER_FILES} ${CMAKE_BINARY_DIR}/assets.txt tools/web_compress.js
		VERBATIM
	)
	set(PAGE_FILES ${PAGE_DIR}/open-ysf.data)
	foreach(PAGE_FILE index.html page.js page.css touch.js touch.css)
		string(REPLACE index open-ysf PAGE_FILE_BUILT ${PAGE_DIR}/${PAGE_FILE})
		add_custom_command(
			OUTPUT ${PAGE_FILE_BUILT}
			COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/src/web/${PAGE_FILE} ${PAGE_FILE_BUILT}
			COMMAND ${WEB_COMPRESS} ${PAGE_FILE_BUILT}
			DEPENDS src/web/${PAGE_FILE} tools/web_compress.js
		)
		list(APPEND PAGE_FILES ${PAGE_FILE_BUILT})
	endforeach()
	add_custom_target(open-ysf-page-files DEPENDS ${PAGE_FILES})
	add_dependencies(open-ysf open-ysf-page-files)
	add_custom_command(TARGET open-ysf POST_BUILD COMMAND ${WEB_COMPRESS} ${PAGE_DIR}/open-ysf.js ${PAGE_DIR}/open-ysf.wasm VERBATIM)
endif()

# open-ysf-tests, run them by: ctest --test-dir build -j
file(GLOB OPENYSF_TESTS_SOURCES CONFIGURE_DEPENDS tests/*.cpp tests/*.h tests/unit/*.cpp)
add_executable(open-ysf-tests ${OPENYSF_TESTS_SOURCES})
target_link_libraries(open-ysf-tests PRIVATE open-ysf-lib)
target_link_options(open-ysf-tests PRIVATE ${OPENYSF_LINK_FOR_NODE})
target_compile_definitions(open-ysf-tests PRIVATE $<$<BOOL:${EMSCRIPTEN}>:OPENYSF_TESTS_IN_NODE>)
# not src/ itself, its math.h would hide the standard one
target_include_directories(open-ysf-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${OPENYSF_SHADERS_DIR})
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
if(EMSCRIPTEN)
	# node has no WebGL, so suites that draw run on a page. Of the other tests only these know how to start the game on one
	add_executable(open-ysf-tests-page tests/main.cpp tests/unit/test_gpu.cpp tests/unit/test_land_map.cpp tests/unit/test_nature.cpp tests/unit/test_weather.cpp)
	set(PAGE_TARGETS open-ysf-tests-page)
	target_link_libraries(open-ysf-tests-page PRIVATE open-ysf-lib)
	target_include_directories(open-ysf-tests-page PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${OPENYSF_SHADERS_DIR})
	target_compile_definitions(open-ysf-tests-page PRIVATE OPENYSF_FIXTURES_DIR="/fixtures")
	target_compile_options(open-ysf-tests-page PRIVATE -UNDEBUG)
	target_link_options(open-ysf-tests-page PRIVATE ${OPENYSF_LINK_FOR_PAGE} -sEXIT_RUNTIME "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures@/fixtures")
	foreach(DEPTH fast slow) # see gpu_init() of gpu_webgl.cpp
		foreach(PAGE_SUITE test_gpu test_land_map_picture test_nature_picture test_weather_picture) # those with TEST_NEEDS_GPU()
			add_test(NAME page_${PAGE_SUITE}_${DEPTH}_depth COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web_run.py $<TARGET_FILE:open-ysf-tests-page> ${PAGE_SUITE})
			set_tests_properties(page_${PAGE_SUITE}_${DEPTH}_depth PROPERTIES ENVIRONMENT "OPENYSF_DEPTH=${DEPTH}" SKIP_RETURN_CODE 77 TIMEOUT 600)
		endforeach()
		foreach(E2E_NAME test_web test_rendering test_assets_maps)
			add_test(NAME e2e_${E2E_NAME}_${DEPTH}_depth COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/${E2E_NAME}.py)
			set_tests_properties(e2e_${E2E_NAME}_${DEPTH}_depth PROPERTIES
				ENVIRONMENT "OPENYSF_WEB=${PAGE_DIR}/open-ysf.html;OPENYSF_DEPTH=${DEPTH};PYTHONDONTWRITEBYTECODE=1" SKIP_RETURN_CODE 77 TIMEOUT 1200)
		endforeach()
	endforeach()
elseif(Python3_Interpreter_FOUND)
	set(E2E_SHARDS_test_assets_aircraft 4) # takes long, runs as that many tests at once
	set(E2E_SHARDS_test_assets_crash 2)
	set(E2E_SHARDS_test_assets_missions 6)
	set(E2E_SHARDS_test_assets_winning 4)
	# they fly, so they run with realistic flight too, as <name>_realistic
	set(E2E_TWICE test_assets_aircraft test_assets_missions test_assets_modes test_assets_winning test_mission test_modes test_pilot)
	file(GLOB E2E_FILES CONFIGURE_DEPENDS tests/e2e/test_*.py)
	foreach(E2E_FILE ${E2E_FILES})
		get_filename_component(E2E_NAME ${E2E_FILE} NAME_WE)
		set(E2E_SHARDS 1)
		if(DEFINED E2E_SHARDS_${E2E_NAME})
			set(E2E_SHARDS ${E2E_SHARDS_${E2E_NAME}})
		endif()
		math(EXPR E2E_LAST "${E2E_SHARDS} - 1")
		foreach(E2E_REALISTIC 0 1)
			if(E2E_REALISTIC AND NOT E2E_NAME IN_LIST E2E_TWICE)
				continue()
			endif()
			foreach(E2E_SHARD RANGE ${E2E_LAST})
				set(E2E_TEST e2e_${E2E_NAME})
				if(E2E_REALISTIC)
					string(APPEND E2E_TEST _realistic)
				endif()
				if(E2E_SHARDS GREATER 1)
					string(APPEND E2E_TEST _${E2E_SHARD})
				endif()
				add_test(NAME ${E2E_TEST} COMMAND ${Python3_EXECUTABLE} ${E2E_FILE})
				set_tests_properties(${E2E_TEST} PROPERTIES
					ENVIRONMENT "OPENYSF_EXE=$<TARGET_FILE:open-ysf>;OPENYSF_SHARD=${E2E_SHARD}/${E2E_SHARDS};OPENYSF_REALISTIC=${E2E_REALISTIC};PYTHONDONTWRITEBYTECODE=1"
					SKIP_RETURN_CODE 77
					TIMEOUT 1200 # drivers that draw by the CPU are slow
				)
			endforeach()
		endforeach()
	endforeach()
else()
	message(WARNING "no Python 3, the end-to-end tests of tests/e2e are left out")
endif()

set_property(TARGET open-ysf-lib open-ysf open-ysf-tests ${PAGE_TARGETS}
	PROPERTY
		CXX_STANDARD 20
		CMAKE_CXX_STANDARD_REQUIRED YES
		CMAKE_CXX_EXTENSIONS NO
)

# a * b + c is rounded twice on every computer, so that mountains and trees are the same for all who play together
target_compile_options(open-ysf-lib PUBLIC $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-ffp-contract=off>)

if (${OPENYSF_PEDANTIC_BUILD})
	# what isn't given a value is zero, that's how the code is written
	target_compile_options(open-ysf-lib
		PUBLIC
			$<$<CXX_COMPILER_ID:MSVC>:/W4>
			$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic -Wno-nested-anon-types -Wno-missing-field-initializers>
	)
	# they compile headers of src/shaders, and need only some of the functions there
	set_property(SOURCE src/nature.cpp src/terrain.cpp src/weather.cpp APPEND PROPERTY COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wno-unused-function>")
	# only our own code has to be without warnings
	target_include_directories(open-ysf-lib SYSTEM PUBLIC $<TARGET_PROPERTY:mu,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
