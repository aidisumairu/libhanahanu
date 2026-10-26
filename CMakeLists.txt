#	libhanahanu: the base Hanatoka Engine (Windows XP-era PC games) and Hanuka Engine (Sega consoles) share: core, platform
#	(SDL3: window, input, audio, dialogs, the opengl and vulkan backends) and the dev mode's shell. README.md.
#
#	The engines add it as a subdirectory (their `libhanahanu` submodule, else the sibling checkout):
#
#		add_subdirectory(libhanahanu)
#		target_link_libraries(<target> PUBLIC hanahanu::core hanahanu::platform hanahanu::dev)
#
#	On its own (to check that it builds): cmake --preset msvc && cmake --build --preset msvc-debug

cmake_minimum_required(VERSION 3.28)

project(libhanahanu
	VERSION 0.1.0
	DESCRIPTION "The base Hanatoka Engine and Hanuka Engine share"
	LANGUAGES C CXX)

option(HANAHANU_WARNINGS_AS_ERRORS "Treat compiler warnings in libhanahanu's and the engines' own targets as errors" OFF)
option(HANAHANU_USE_SYSTEM_SDL3 "Use an installed SDL3 (find_package) instead of fetching the pinned release" OFF)

if (PROJECT_IS_TOP_LEVEL)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

include(HanahanuNotices)
hanahanu_add_notice("libhanahanu" "${CMAKE_CURRENT_LIST_DIR}/LICENSE")
include(HanahanuCompilerOptions)
include(HanahanuSDL3)
include(HanahanuVulkan)
include(HanahanuHlsl)
include(HanahanuAgility)
include(HanahanuD3d12Ma)
include(HanahanuVma)
include(HanahanuImGui)

add_subdirectory(source/hanahanu)
