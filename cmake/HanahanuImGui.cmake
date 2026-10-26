#	Dear ImGui (MIT), the dev mode's UI (Hanuka's decision, 2026-10-16).
#
#	The pinned release of the docking branch through FetchContent (checked by its SHA-256), built as a static library
#	with the SDL3 platform backend and the renderer backends the engines' graphics backends use (SDL_Renderer, OpenGL 3 /
#	OpenGL ES 3, Vulkan; DirectX 11 and 12 on Windows). Nothing of ImGui is in the repo.
#	Result: the target hanahanu::imgui (includes: "imgui.h", "imgui_impl_sdl3.h", "imgui_impl_sdlrenderer3.h",
#	"imgui_impl_opengl3.h", "imgui_impl_vulkan.h"; on Windows "imgui_impl_dx11.h", "imgui_impl_dx12.h").

set(HANAHANU_IMGUI_VERSION "1.92.9b-docking")
set(HANAHANU_IMGUI_SHA256 "90ded916bd57db2e0e171b6b098940a47c6f5042725dcdc67fb19940ca8bfdcc")

include(FetchContent)

FetchContent_Declare(imgui
	URL "https://github.com/ocornut/imgui/archive/refs/tags/v${HANAHANU_IMGUI_VERSION}.tar.gz"
	URL_HASH "SHA256=${HANAHANU_IMGUI_SHA256}"
	DOWNLOAD_EXTRACT_TIMESTAMP ON)
FetchContent_MakeAvailable(imgui)		# ImGui has no CMake project: only the sources are made available
hanahanu_add_notice("Dear ImGui ${HANAHANU_IMGUI_VERSION}" "${imgui_SOURCE_DIR}/LICENSE.txt")

add_library(hanahanu_imgui STATIC
	"${imgui_SOURCE_DIR}/imgui.cpp"
	"${imgui_SOURCE_DIR}/imgui_demo.cpp"
	"${imgui_SOURCE_DIR}/imgui_draw.cpp"
	"${imgui_SOURCE_DIR}/imgui_tables.cpp"
	"${imgui_SOURCE_DIR}/imgui_widgets.cpp"
	"${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
	"${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp"
	"${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp"
	"${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp")
add_library(hanahanu::imgui ALIAS hanahanu_imgui)
target_compile_features(hanahanu_imgui PUBLIC cxx_std_20)
target_include_directories(hanahanu_imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_compile_definitions(hanahanu_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(hanahanu_imgui PUBLIC SDL3::SDL3 hanahanu::vulkan_headers)		# Vulkan: loaded at run time (VK_NO_PROTOTYPES)
if(WIN32)
	target_sources(hanahanu_imgui PRIVATE "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp" "${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp")
	target_link_libraries(hanahanu_imgui PUBLIC hanahanu::agility d3d11 d3d12 dxgi d3dcompiler)
endif()
if(ANDROID)
	# ImGui's OpenGL backend on OpenGL ES 3 (it links the system's GLES library)
	target_compile_definitions(hanahanu_imgui PUBLIC IMGUI_IMPL_OPENGL_ES3)
	target_link_libraries(hanahanu_imgui PUBLIC GLESv3)
endif()
