/*
*	Image files: PNG output of a framebuffer (screenshots, check runs, the dev mode's screenshot hotkey).
*
*	Our own minimal writer: RGB, 8 bits per channel, uncompressed deflate blocks (the files are large but any viewer
*	reads them; compression isn't needed for screenshots).
*/

#pragma once

#include "hanahanu/core/Framebuffer.h"

#include <filesystem>
#include <vector>


namespace hanahanu::image
{

	std::vector<uint8> encodePng(const Framebuffer& framebuffer);
	bool writePng(const std::filesystem::path& path, const Framebuffer& framebuffer);

}
