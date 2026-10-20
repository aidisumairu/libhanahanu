/*
*	PNG writer (see ImageFile.h). Format: PNG specification (W3C, 2003), zlib (RFC 1950), deflate stored blocks
*	(RFC 1951 section 3.2.4).
*/

#include "hanahanu/core/ImageFile.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <string_view>


namespace hanahanu::image
{

	namespace
	{
		std::array<uint32, 256> makeCrcTable()
		{
			std::array<uint32, 256> table {};
			for (uint32 n = 0; n < 256; ++n)
			{
				uint32 c = n;
				for (int k = 0; k < 8; ++k)
					c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
				table[n] = c;
			}
			return table;
		}

		uint32 crc32(const uint8* data, size_t size, uint32 crc = 0)
		{
			static const std::array<uint32, 256> TABLE = makeCrcTable();
			crc = ~crc;
			for (size_t i = 0; i < size; ++i)
				crc = TABLE[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
			return ~crc;
		}

		void put32(std::vector<uint8>& out, uint32 value)
		{
			out.push_back(static_cast<uint8>(value >> 24));
			out.push_back(static_cast<uint8>(value >> 16));
			out.push_back(static_cast<uint8>(value >> 8));
			out.push_back(static_cast<uint8>(value));
		}

		void writeChunk(std::vector<uint8>& out, std::string_view type, const std::vector<uint8>& data)
		{
			put32(out, static_cast<uint32>(data.size()));
			const size_t typeStart = out.size();
			out.insert(out.end(), type.begin(), type.end());
			out.insert(out.end(), data.begin(), data.end());
			put32(out, crc32(out.data() + typeStart, out.size() - typeStart));
		}
	}


	std::vector<uint8> encodePng(const Framebuffer& framebuffer)
	{
		const int width = framebuffer.getWidth();
		const int height = framebuffer.getHeight();

		// Raw scanlines: filter byte 0 (none), then RGB
		std::vector<uint8> raw;
		raw.reserve(static_cast<size_t>(height) * (1 + width * 3));
		for (int y = 0; y < height; ++y)
		{
			raw.push_back(0);
			const uint32* row = framebuffer.getRow(y);
			for (int x = 0; x < width; ++x)
			{
				raw.push_back(static_cast<uint8>(row[x] >> 16));
				raw.push_back(static_cast<uint8>(row[x] >> 8));
				raw.push_back(static_cast<uint8>(row[x]));
			}
		}

		// zlib stream of stored deflate blocks (at most 65535 bytes each)
		std::vector<uint8> zlib = { 0x78, 0x01 };
		size_t position = 0;
		do
		{
			const size_t blockSize = std::min<size_t>(raw.size() - position, 65535);
			const bool last = (position + blockSize == raw.size());
			zlib.push_back(last ? 1 : 0);
			zlib.push_back(static_cast<uint8>(blockSize));
			zlib.push_back(static_cast<uint8>(blockSize >> 8));
			zlib.push_back(static_cast<uint8>(~blockSize));
			zlib.push_back(static_cast<uint8>(~blockSize >> 8));
			zlib.insert(zlib.end(), raw.begin() + position, raw.begin() + position + blockSize);
			position += blockSize;
		}
		while (position < raw.size());

		uint32 a = 1;
		uint32 b = 0;
		for (const uint8 byte : raw)
		{
			a = (a + byte) % 65521;
			b = (b + a) % 65521;
		}
		put32(zlib, (b << 16) | a);

		std::vector<uint8> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
		std::vector<uint8> header;
		put32(header, static_cast<uint32>(width));
		put32(header, static_cast<uint32>(height));
		header.insert(header.end(), { 8, 2, 0, 0, 0 });		// 8 bits, RGB, deflate, no filter method, no interlace
		writeChunk(png, "IHDR", header);
		writeChunk(png, "IDAT", zlib);
		writeChunk(png, "IEND", {});
		return png;
	}

	bool writePng(const std::filesystem::path& path, const Framebuffer& framebuffer)
	{
		const std::vector<uint8> png = encodePng(framebuffer);
		std::ofstream stream(path, std::ios::binary | std::ios::trunc);
		if (!stream)
			return false;
		stream.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
		return static_cast<bool>(stream);
	}

}
