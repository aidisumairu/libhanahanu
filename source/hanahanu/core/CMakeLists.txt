#	hanahanu::core: types, logging, asserts, JSON, files, SHA-1, images, the
#	framebuffer, state archives. No dependencies besides the C++ standard library.

add_library(hanahanu_core STATIC
	Assert.cpp
	Assert.h
	File.cpp
	File.h
	Framebuffer.h
	ImageFile.cpp
	ImageFile.h
	Json.cpp
	Json.h
	Log.cpp
	Log.h
	Sha1.cpp
	Sha1.h
	StateArchive.cpp
	StateArchive.h
	Types.h)
add_library(hanahanu::core ALIAS hanahanu_core)
hanahanu_target_options(hanahanu_core)
target_include_directories(hanahanu_core PUBLIC "${PROJECT_SOURCE_DIR}/source")
if (ANDROID)
	target_link_libraries(hanahanu_core PRIVATE log)		# (Log.cpp: the console is logcat)
endif()
