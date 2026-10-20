/*
*	Whole-file reads and writes.
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>


namespace hanahanu::file
{

	std::optional<std::vector<uint8>> readBinary(const std::filesystem::path& path);
	std::optional<std::string> readText(const std::filesystem::path& path);

	// Written to "<path>.tmp" first, then renamed over the file: a crash mid-write never leaves half a settings file
	bool writeText(const std::filesystem::path& path, std::string_view text);

	// A file can be made in the folder (a probe file written and removed)
	bool isWritableFolder(const std::filesystem::path& folder);

}
