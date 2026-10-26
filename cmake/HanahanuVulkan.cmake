#	The vulkan backend's dependencies (README.md, "Dependencies"): the Vulkan SDK only (user decision 2026-10-18,
#	replacing the fetched Khronos Vulkan-Headers and the glslang source build):
#
#	- The Vulkan headers through find_package(Vulkan) (the SDK named by VULKAN_SDK; on Windows without it, the newest
#	  C:/VulkanSDK/<version>; Linux: the distribution's Vulkan development package or the SDK; Android: the NDK's).
#	  Header-only for us: the API is loaded at run time (SDL_Vulkan_GetVkGetInstanceProcAddr, VK_NO_PROTOTYPES), no
#	  loader library is linked. Result: the target hanahanu::vulkan_headers.
#	- glslang, only with HANAHANU_BUILD_SHADERS=ON: the SDK's glslangValidator; the target hanahanu_shaders remakes the
#	  committed SPIR-V headers (source/hanahanu/platform/gpu/shaders/spirv/) from our GLSL. Normal builds use the
#	  committed SPIR-V.

if (WIN32 AND NOT DEFINED ENV{VULKAN_SDK})
	file(GLOB HANAHANU_VULKAN_SDKS LIST_DIRECTORIES true "C:/VulkanSDK/*")
	list(FILTER HANAHANU_VULKAN_SDKS INCLUDE REGEX "/[0-9.]+$")
	if (HANAHANU_VULKAN_SDKS)
		list(SORT HANAHANU_VULKAN_SDKS COMPARE NATURAL ORDER DESCENDING)
		list(GET HANAHANU_VULKAN_SDKS 0 HANAHANU_VULKAN_SDK)
		set(ENV{VULKAN_SDK} "${HANAHANU_VULKAN_SDK}")
		message(STATUS "Vulkan SDK: VULKAN_SDK not set, using ${HANAHANU_VULKAN_SDK}")
	endif()
endif()

find_package(Vulkan OPTIONAL_COMPONENTS glslangValidator)		# (only HANAHANU_BUILD_SHADERS needs it)
if (NOT TARGET Vulkan::Headers)
	message(FATAL_ERROR "The Vulkan SDK is needed (https://vulkan.lunarg.com/sdk/home; VULKAN_SDK names it): its headers "
		"for the vulkan backend")
endif()
message(STATUS "Vulkan headers: ${Vulkan_INCLUDE_DIRS} (${Vulkan_VERSION})")

# The headers' notice: their own copyright comment (no license file ships beside them)
file(READ "${Vulkan_INCLUDE_DIRS}/vulkan/vulkan_core.h" vulkanCore LIMIT 1024)
string(REGEX MATCH "Copyright[^
]*
[^S]*SPDX-License-Identifier:[^
]*" vulkanNotice "${vulkanCore}")
string(REPLACE "** " "" vulkanNotice "${vulkanNotice}")
string(REPLACE "**" "" vulkanNotice "${vulkanNotice}")
file(WRITE "${CMAKE_BINARY_DIR}/generated/hanahanu/VulkanHeadersNotice.txt" "${vulkanNotice}
")
hanahanu_add_notice("Vulkan headers ${Vulkan_VERSION}" "${CMAKE_BINARY_DIR}/generated/hanahanu/VulkanHeadersNotice.txt")

add_library(hanahanu_vulkan_headers INTERFACE)
add_library(hanahanu::vulkan_headers ALIAS hanahanu_vulkan_headers)
target_link_libraries(hanahanu_vulkan_headers INTERFACE Vulkan::Headers)
target_compile_definitions(hanahanu_vulkan_headers INTERFACE VK_NO_PROTOTYPES)

option(HANAHANU_BUILD_SHADERS "Remake the vulkan backend's committed SPIR-V (the Vulkan SDK's glslangValidator)" OFF)
if (HANAHANU_BUILD_SHADERS AND NOT Vulkan_GLSLANG_VALIDATOR_EXECUTABLE)
	message(FATAL_ERROR "HANAHANU_BUILD_SHADERS: the Vulkan SDK's glslangValidator wasn't found")
elseif (HANAHANU_BUILD_SHADERS)
	message(STATUS "SPIR-V: ${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}")
endif()

# hanahanu_add_spirv(TARGET <target> SOURCE_DIR <dir> OUTPUT_DIR <dir> SHADERS <file>... DEPENDS <file>... [OPENGL]): each
# GLSL shader into <OUTPUT_DIR>/<file>.h (a uint32 array named SPIRV_<FILE>, e.g. vulkan_frame.frag -> SPIRV_VULKAN_FRAME_FRAG),
# with HANAHANU_BUILD_SHADERS only; the outputs are committed. For Vulkan 1.1, or with OPENGL for OpenGL (4.6 / ARB_gl_spirv)
function(hanahanu_add_spirv)
	cmake_parse_arguments(ARG "OPENGL" "TARGET;SOURCE_DIR;OUTPUT_DIR" "SHADERS;DEPENDS" ${ARGN})
	if (NOT HANAHANU_BUILD_SHADERS)
		return()
	endif()
	if (ARG_OPENGL)
		set(environment -G --target-env opengl)
	else()
		set(environment -V --target-env vulkan1.1)
	endif()
	set(outputs)
	foreach(shader IN LISTS ARG_SHADERS)
		string(TOUPPER "SPIRV_${shader}" variable)
		string(REPLACE "." "_" variable "${variable}")
		set(output "${ARG_OUTPUT_DIR}/${shader}.h")
		add_custom_command(OUTPUT "${output}"
			COMMAND "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}" ${environment} --vn "${variable}" -o "${output}" "${ARG_SOURCE_DIR}/${shader}"
			DEPENDS "${ARG_SOURCE_DIR}/${shader}" ${ARG_DEPENDS}
			COMMENT "SPIR-V: ${shader}"
			VERBATIM)
		list(APPEND outputs "${output}")
	endforeach()
	add_custom_target(${ARG_TARGET} ALL DEPENDS ${outputs})
endfunction()
