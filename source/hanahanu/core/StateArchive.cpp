/*
*	Save state archive (see StateArchive.h). Chunk: tag (4 bytes), version (u32), payload size (u32), payload.
*/

#include "hanahanu/core/StateArchive.h"


namespace hanahanu
{

	void StateArchive::raw(uint8* data, size_t size)
	{
		if (!isLoading())
		{
			mOutput->insert(mOutput->end(), data, data + size);
			return;
		}
		const size_t limit = mOpenChunks.empty() ? mInputSize : mOpenChunks.back();
		if (hasError() || mPosition + size > limit)
		{
			setError("truncated state");
			std::memset(data, 0, size);
			return;
		}
		std::memcpy(data, mInput + mPosition, size);
		mPosition += size;
	}

	void StateArchive::bytes(uint8* data, size_t size)
	{
		raw(data, size);
	}

	void StateArchive::byteVector(std::vector<uint8>& data, size_t maxSize)
	{
		uint32 size = static_cast<uint32>(data.size());
		value(size);
		if (isLoading())
		{
			if (hasError() || size > maxSize)
			{
				setError("bad byte count");
				return;
			}
			data.resize(size);
		}
		if (size > 0)
			raw(data.data(), size);
	}

	void StateArchive::value(std::string& text)
	{
		std::vector<uint8> data(text.begin(), text.end());
		byteVector(data, 1 << 20);
		if (isLoading() && !hasError())
			text.assign(data.begin(), data.end());
	}

	bool StateArchive::chunk(const char tag[4], uint32 version)
	{
		if (hasError())
			return false;
		if (!isLoading())
		{
			mOutput->insert(mOutput->end(), tag, tag + 4);
			value(version);
			mOpenChunks.push_back(mOutput->size());
			uint32 size = 0;
			value(size);		// patched by endChunk
			mVersion = version;
			return true;
		}
		uint8 header[4];
		raw(header, 4);
		uint32 stored = 0, size = 0;
		value(stored);
		value(size);
		if (hasError())
			return false;
		if (std::memcmp(header, tag, 4) != 0)
		{
			setError(std::string("expected the part \"") + std::string(tag, 4) + "\", found \"" + std::string(reinterpret_cast<const char*>(header), 4) + "\"");
			return false;
		}
		if (stored > version)
		{
			setError(std::string("the part \"") + std::string(tag, 4) + "\" is newer (version " + std::to_string(stored) + ") than this build reads");
			return false;
		}
		const size_t limit = mOpenChunks.empty() ? mInputSize : mOpenChunks.back();
		if (mPosition + size > limit)
		{
			setError("truncated state");
			return false;
		}
		mOpenChunks.push_back(mPosition + size);
		mVersion = stored;
		return true;
	}

	void StateArchive::endChunk()
	{
		if (mOpenChunks.empty())
		{
			setError("endChunk without a chunk");
			return;
		}
		const size_t mark = mOpenChunks.back();
		mOpenChunks.pop_back();
		if (!isLoading())
		{
			const uint32 size = static_cast<uint32>(mOutput->size() - (mark + 4));
			for (int i = 0; i < 4; ++i)
				(*mOutput)[mark + i] = static_cast<uint8>(size >> (8 * i));
			return;
		}
		if (!hasError())
			mPosition = mark;		// what an older reader doesn't know of a part's end is skipped
	}

	bool StateArchive::nextChunkIs(const char tag[4]) const
	{
		return isLoading() && !hasError() && mPosition + 12 <= mInputSize && std::memcmp(mInput + mPosition, tag, 4) == 0;
	}

}
