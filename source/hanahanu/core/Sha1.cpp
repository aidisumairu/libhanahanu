/*
*	SHA-1 (see Sha1.h), from the standard's description (FIPS 180-4, section 6.1).
*/

#include "hanahanu/core/Sha1.h"

#include <algorithm>
#include <cstring>
#include <format>


namespace hanahanu
{

	namespace
	{
		uint32 rotl(uint32 value, int bits)		{ return (value << bits) | (value >> (32 - bits)); }
	}

	void Sha1::reset()
	{
		mState[0] = 0x67452301;
		mState[1] = 0xEFCDAB89;
		mState[2] = 0x98BADCFE;
		mState[3] = 0x10325476;
		mState[4] = 0xC3D2E1F0;
		mLength = 0;
		mBuffered = 0;
	}

	void Sha1::block(const uint8* data)
	{
		uint32 w[80];
		for (int t = 0; t < 16; ++t)
			w[t] = (uint32(data[t * 4]) << 24) | (uint32(data[t * 4 + 1]) << 16) | (uint32(data[t * 4 + 2]) << 8) | data[t * 4 + 3];
		for (int t = 16; t < 80; ++t)
			w[t] = rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
		uint32 a = mState[0], b = mState[1], c = mState[2], d = mState[3], e = mState[4];
		for (int t = 0; t < 80; ++t)
		{
			uint32 f, k;
			if (t < 20)			{ f = (b & c) | (~b & d);  k = 0x5A827999; }
			else if (t < 40)	{ f = b ^ c ^ d;  k = 0x6ED9EBA1; }
			else if (t < 60)	{ f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDC; }
			else				{ f = b ^ c ^ d;  k = 0xCA62C1D6; }
			const uint32 temp = rotl(a, 5) + f + e + k + w[t];
			e = d;
			d = c;
			c = rotl(b, 30);
			b = a;
			a = temp;
		}
		mState[0] += a;
		mState[1] += b;
		mState[2] += c;
		mState[3] += d;
		mState[4] += e;
	}

	void Sha1::update(const void* data, size_t size)
	{
		const uint8* bytes = static_cast<const uint8*>(data);
		mLength += size;
		while (size > 0)
		{
			if (mBuffered == 0 && size >= 64)
			{
				block(bytes);
				bytes += 64;
				size -= 64;
				continue;
			}
			const size_t take = std::min(size, 64 - mBuffered);
			std::memcpy(mBuffer + mBuffered, bytes, take);
			mBuffered += take;
			bytes += take;
			size -= take;
			if (mBuffered == 64)
			{
				block(mBuffer);
				mBuffered = 0;
			}
		}
	}

	std::array<uint8, 20> Sha1::finish()
	{
		// Padding: 0x80, zeros to 56 bytes in the block, the message length in bits (big-endian 64-bit)
		const uint64 bits = mLength * 8;
		const uint8 one = 0x80;
		update(&one, 1);
		const uint8 zero = 0;
		while (mBuffered != 56)
			update(&zero, 1);
		uint8 length[8];
		for (int i = 0; i < 8; ++i)
			length[i] = static_cast<uint8>(bits >> (56 - 8 * i));
		update(length, 8);
		std::array<uint8, 20> digest {};
		for (int i = 0; i < 5; ++i)
			for (int j = 0; j < 4; ++j)
				digest[size_t(i * 4 + j)] = static_cast<uint8>(mState[i] >> (24 - 8 * j));
		reset();
		return digest;
	}

	std::string sha1Hex(const void* data, size_t size)
	{
		Sha1 sha;
		sha.update(data, size);
		std::string text;
		for (const uint8 byte : sha.finish())
			text += std::format("{:02x}", byte);
		return text;
	}

}
