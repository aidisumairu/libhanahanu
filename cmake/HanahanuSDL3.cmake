#	SDL3 (zlib license), the platform layer's only dependency.
#
#	Default: the pinned release tarball through FetchContent (checked by its SHA-256), built as a static library into the
#	build folder; nothing of SDL is in the repo. HANAHANU_USE_SYSTEM_SDL3=ON uses an installed SDL3 instead.
#	Result: the target SDL3::SDL3.

set(HANAHANU_SDL3_VERSION "3.4.18")
set(HANAHANU_SDL3_SHA256 "9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3")

if (HANAHANU_USE_SYSTEM_SDL3)
	find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3)
	return()
endif()

include(FetchContent)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)

FetchContent_Declare(SDL3
	URL "https://github.com/libsdl-org/SDL/releases/download/release-${HANAHANU_SDL3_VERSION}/SDL3-${HANAHANU_SDL3_VERSION}.tar.gz"
	URL_HASH "SHA256=${HANAHANU_SDL3_SHA256}"
	DOWNLOAD_EXTRACT_TIMESTAMP ON
	EXCLUDE_FROM_ALL
	SYSTEM)
FetchContent_MakeAvailable(SDL3)
hanahanu_add_notice("SDL ${HANAHANU_SDL3_VERSION}" "${sdl3_SOURCE_DIR}/LICENSE.txt")

if (NOT TARGET SDL3::SDL3)
	add_library(SDL3::SDL3 ALIAS SDL3-static)
endif()
