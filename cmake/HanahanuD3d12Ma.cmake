#	D3D12MemoryAllocator (AMD, MIT; docs/GRAPHICS_BACKENDS.md 2.4, 5.4), Windows only: the release as the user added it,
#	extracted, in deps/D3D12MemoryAllocator-<version>/. Built as a static library on the Agility SDK's headers (the same
#	d3d12.h as the backends).
#
#	Result: the target hanahanu::d3d12ma (include: "D3D12MemAlloc.h").

if (NOT WIN32)
	return()
endif()

set(HANAHANU_D3D12MA_DIR "${CMAKE_CURRENT_LIST_DIR}/../deps/D3D12MemoryAllocator-3.2.0")
cmake_path(NORMAL_PATH HANAHANU_D3D12MA_DIR)
if (NOT EXISTS "${HANAHANU_D3D12MA_DIR}/include/D3D12MemAlloc.h")
	message(FATAL_ERROR "D3D12MemoryAllocator isn't at ${HANAHANU_D3D12MA_DIR}")
endif()
hanahanu_add_notice("D3D12MemoryAllocator 3.2.0" "${HANAHANU_D3D12MA_DIR}/LICENSE.txt")
add_library(hanahanu_d3d12ma STATIC "${HANAHANU_D3D12MA_DIR}/src/D3D12MemAlloc.cpp")
add_library(hanahanu::d3d12ma ALIAS hanahanu_d3d12ma)
target_compile_features(hanahanu_d3d12ma PUBLIC cxx_std_20)
target_include_directories(hanahanu_d3d12ma SYSTEM PUBLIC "${HANAHANU_D3D12MA_DIR}/include")
target_link_libraries(hanahanu_d3d12ma PUBLIC hanahanu::agility d3d12 dxgi)
