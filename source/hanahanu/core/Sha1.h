/*
*	SHA-1 (FIPS 180-4), our own implementation: identifies the player's game version (a game names its supported
*	versions' data files by their SHA-1, app/GameFolder.h). Not for security.
*
*	  std::string hex = sha1Hex(bytes.data(), bytes.size());        // 40 lowercase hex digits
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <array>
#include <string>


namespace hanahanu
{

	class Sha1
	{
	public:
		Sha1()										{ reset(); }
		void reset();
		void update(const void* data, size_t size);
		std::array<uint8, 20> finish();

	private:
		void block(const uint8* data);

	private:
		uint32 mState[5] = {};
		uint64 mLength = 0;			// bytes
		uint8 mBuffer[64] = {};
		size_t mBuffered = 0;
	};

	std::string sha1Hex(const void* data, size_t size);

}
