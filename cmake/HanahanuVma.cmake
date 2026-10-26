#	VulkanMemoryAllocator (AMD, MIT; docs/GRAPHICS_BACKENDS.md 2.4, 6.4): the release as the user added it, extracted, in
#	deps/VulkanMemoryAllocator-<version>/. Built as a static library (gpu/VulkanMemoryAllocator.cpp) on the Vulkan SDK's
#	headers; its Vulkan functions given at run time (VK_NO_PROTOTYPES: no loader linked, as the backend).
#
#	Result: the target hanahanu::vma (include: "vk_mem_alloc.h").

set(HANAHANU_VMA_DIR "${CMAKE_CURRENT_LIST_DIR}/../deps/VulkanMemoryAllocator-3.4.0")
cmake_path(NORMAL_PATH HANAHANU_VMA_DIR)
if (NOT EXISTS "${HANAHANU_VMA_DIR}/include/vk_mem_alloc.h")
	message(FATAL_ERROR "VulkanMemoryAllocator isn't at ${HANAHANU_VMA_DIR}")
endif()
hanahanu_add_notice("VulkanMemoryAllocator 3.4.0" "${HANAHANU_VMA_DIR}/LICENSE.txt")
add_library(hanahanu_vma STATIC "${CMAKE_CURRENT_LIST_DIR}/../source/hanahanu/platform/gpu/VulkanMemoryAllocator.cpp")
add_library(hanahanu::vma ALIAS hanahanu_vma)
target_compile_features(hanahanu_vma PUBLIC cxx_std_20)
target_include_directories(hanahanu_vma SYSTEM PUBLIC "${HANAHANU_VMA_DIR}/include")
target_compile_definitions(hanahanu_vma PUBLIC VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
target_link_libraries(hanahanu_vma PUBLIC hanahanu::vulkan_headers)
