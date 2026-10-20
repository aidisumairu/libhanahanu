/*
*	Whole-file reads and writes (see File.h).
*/

#include "hanahanu/core/File.h"

#include <fstream>


namespace hanahanu::file
{

	std::optional<std::vector<uint8>> readBinary(const std::filesystem::path& path)
	{
		std::ifstream stream(path, std::ios::binary | std::ios::ate);
		if (!stream)
			return std::nullopt;
		const std::streamoff size = stream.tellg();
		if (size < 0)
			return std::nullopt;
		std::vector<uint8> data(static_cast<size_t>(size));
		stream.seekg(0);
		if (size > 0 && !stream.read(reinterpret_cast<char*>(data.data()), size))
			return std::nullopt;
		return data;
	}

	std::optional<std::string> readText(const std::filesystem::path& path)
	{
		std::optional<std::vector<uint8>> data = readBinary(path);
		if (!data.has_value())
			return std::nullopt;
		return std::string(data->begin(), data->end());
	}

	bool writeText(const std::filesystem::path& path, std::string_view text)
	{
		std::filesystem::path tempPath = path;
		tempPath += ".tmp";
		{
			std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
			if (!stream)
				return false;
			stream.write(text.data(), static_cast<std::streamsize>(text.size()));
			if (!stream)
				return false;
		}
		std::error_code error;
		std::filesystem::rename(tempPath, path, error);
		if (error)
		{
			std::filesystem::remove(tempPath, error);
			return false;
		}
		return true;
	}

	bool isWritableFolder(const std::filesystem::path& folder)
	{
		const std::filesystem::path probe = folder / ".hanahanu-write-test";
		{
			std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
			if (!stream)
				return false;
			stream << "ok";
			if (!stream)
				return false;
		}
		std::error_code error;
		std::filesystem::remove(probe, error);
		return true;
	}

}
