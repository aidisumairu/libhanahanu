#	hanahanu::platform: everything that talks to SDL3: start-up, paths, window and
#	presentation, input, audio output, the file and folder dialogs; the graphics backends (gpu/: software,
#	opengl-software, opengl, vulkan; d3d11 and d3d12 on Windows), on
#	which an engine adds its own drawing (gpu::BackendExtension).

add_library(hanahanu_platform STATIC
	AudioOutput.cpp
	AudioOutput.h
	FileDialog.cpp
	FileDialog.h
	HighPerformanceGpu.h
	ImageTexture.cpp
	ImageTexture.h
	Input.cpp
	Input.h
	Platform.cpp
	Platform.h
	Touch.cpp
	Touch.h
	Window.cpp
	Window.h
	gpu/GlFunctions.cpp
	gpu/GlFunctions.h
	gpu/GpuBackend.cpp
	gpu/GpuBackend.h
	gpu/OpenGlBackend.cpp
	gpu/OpenGlBackend.h
	gpu/SoftwareBackend.cpp
	gpu/SoftwareBackend.h
	gpu/VulkanBackend.cpp
	gpu/VulkanBackend.h
	gpu/VulkanFunctions.cpp
	gpu/VulkanFunctions.h
	gpu/shaders/present_rules.glsl
	gpu/shaders/vulkan_present.frag
	gpu/shaders/vulkan_quad.vert
	gpu/shaders/opengl_present.frag
	gpu/shaders/opengl_quad.vert)
add_library(hanahanu::platform ALIAS hanahanu_platform)
if (WIN32)
	# The Direct3D backends: the system's d3d11 / d3d12 / dxgi; their presentation shader compiled at build time
	target_sources(hanahanu_platform PRIVATE
		gpu/D3dCommon.cpp
		gpu/D3dCommon.h
		gpu/D3d11Backend.cpp
		gpu/D3d11Backend.h
		gpu/D3d12Backend.cpp
		gpu/D3d12Backend.h)
	# (the Agility SDK's headers and D3D12MA public: an engine's d3d12 extension sees the same d3d12.h and allocator)
	target_link_libraries(hanahanu_platform PUBLIC hanahanu::agility hanahanu::d3d12ma PRIVATE d3d11 d3d12 dxgi dxguid)
	hanahanu_add_hlsl(TARGET hanahanu_platform NAME d3d_present
		SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/d3d_present.hlsl"
		DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/present_rules.hlsl"
		PS_6_6_DEFINE BINDLESS
		OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/hanahanu/platform/gpu")
endif()
hanahanu_target_options(hanahanu_platform)
target_link_libraries(hanahanu_platform PUBLIC hanahanu::core SDL3::SDL3 hanahanu::vma PRIVATE hanahanu::imgui hanahanu::vulkan_headers)

# The shared GLSL rules (gpu/shaders/present_rules.glsl; also in the vulkan backend's SPIR-V) as C++
# strings for the opengl backends: generated into the build folder, again when a file changes
function(hanahanu_embed_glsl source header variable)
	set(input "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/${source}")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
	file(READ "${input}" HANAHANU_GLSL_TEXT)
	set(HANAHANU_GLSL_SOURCE "${source}")
	set(HANAHANU_GLSL_VARIABLE "${variable}")
	file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/hanahanu/platform/gpu/${header}"
		CONTENT "// Generated from gpu/shaders/@HANAHANU_GLSL_SOURCE@ by libhanahanu's source/hanahanu/platform/CMakeLists.txt\n#pragma once\n\nnamespace hanahanu::platform::gpu\n{\n\tinline constexpr const char* @HANAHANU_GLSL_VARIABLE@ = R\"glsl(\n@HANAHANU_GLSL_TEXT@)glsl\";\n}\n"
		@ONLY)
endfunction()
hanahanu_embed_glsl(present_rules.glsl GlPresentRules.h PRESENT_RULES_GLSL)
target_include_directories(hanahanu_platform PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# The vulkan backend's SPIR-V (committed in gpu/shaders/spirv/), remade from the GLSL with HANAHANU_BUILD_SHADERS=ON
hanahanu_add_spirv(TARGET hanahanu_shaders
	SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders"
	OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/spirv"
	SHADERS vulkan_quad.vert vulkan_present.frag
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/present_rules.glsl")
# The opengl backend's for its SPIR-V path, the same way
hanahanu_add_spirv(TARGET hanahanu_gl_shaders OPENGL
	SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders"
	OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/spirv"
	SHADERS opengl_quad.vert opengl_present.frag
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gpu/shaders/present_rules.glsl")
if (TARGET hanahanu_shaders)
	add_dependencies(hanahanu_platform hanahanu_shaders hanahanu_gl_shaders)
endif()
