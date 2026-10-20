#	hanahanu::dev: the developer mode, Dear ImGui windows over the game. In every build, off by default.

add_library(hanahanu_dev STATIC
	DevMode.cpp
	DevMode.h)
add_library(hanahanu::dev ALIAS hanahanu_dev)
hanahanu_target_options(hanahanu_dev)
target_link_libraries(hanahanu_dev PUBLIC hanahanu::core hanahanu::platform hanahanu::imgui)		# public: game modules draw their own dev panels

