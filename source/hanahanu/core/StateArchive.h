/*
*	Save states: one serialize(StateArchive&) per class writes its state or reads it back, so the two directions can't
*	drift apart. Integers, bools, enums and floating point values in explicit little-endian order (no raw struct copies:
*	the files move between platforms and compilers); arrays element by element; byte vectors and strings with their
*	size. Each part of a state is a chunk with a tag and a version:
*
*	  void Thing::serialize(StateArchive& ar)
*	  {
*	      if (!ar.chunk("THNG", 1))		// reading: the next chunk must be "THNG" with a version up to 1
*	          return;
*	      ar(mCounter, mFlags, mTable);		// any number of values
*	      if (ar.getVersion() >= 2) ...		// (reading an older version)
*	      ar.endChunk();
*	  }
*
*	  std::vector<uint8> data;  StateArchive out(data);  thing.serialize(out);
*	  StateArchive in(data.data(), data.size());  thing.serialize(in);  if (in.hasError()) ... in.getError()
*
*	Reading stops at the first error (wrong tag, newer version, truncated data, a size out of range): later reads
*	give zeros and leave the values as they are; the caller checks hasError() before using what was read.
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <array>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>


namespace hanahanu
{

	class StateArchive
	{
	public:
		// Writing: appends to `output`
		explicit StateArchive(std::vector<uint8>& output) : mOutput(&output) {}
		// Reading
		StateArchive(const uint8* data, size_t size) : mInput(data), mInputSize(size) {}

		bool isLoading() const						{ return nullptr == mOutput; }
		bool hasError() const						{ return !mError.empty(); }
		const std::string& getError() const			{ return mError; }
		void setError(const std::string& error)		{ if (mError.empty()) mError = error; }

		// A chunk: writing, its tag and version (closed by endChunk); reading, the next chunk must have this tag and at
		// most this version (getVersion() gives the stored one). False on an error
		bool chunk(const char tag[4], uint32 version);
		void endChunk();
		uint32 getVersion() const					{ return mVersion; }
		// Reading: true if the next chunk has this tag (optional parts)
		bool nextChunkIs(const char tag[4]) const;

		template<typename... T>
		void operator()(T&... values)				{ (value(values), ...); }

		void bytes(uint8* data, size_t size);
		// A byte vector with its size (reading: up to maxSize bytes, else an error)
		void byteVector(std::vector<uint8>& data, size_t maxSize = size_t(1) << 30);

		template<typename T>
		void value(T& v)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				uint8 b = v ? 1 : 0;
				raw(&b, 1);
				if (isLoading() && !hasError())
					v = (b != 0);
			}
			else if constexpr (std::is_enum_v<T>)
			{
				auto u = static_cast<std::underlying_type_t<T>>(v);
				value(u);
				if (isLoading() && !hasError())
					v = static_cast<T>(u);
			}
			else if constexpr (std::is_integral_v<T>)
			{
				using U = std::make_unsigned_t<T>;
				uint8 b[sizeof(T)];
				if (!isLoading())
				{
					const U u = static_cast<U>(v);
					for (size_t i = 0; i < sizeof(T); ++i)
						b[i] = static_cast<uint8>(u >> (8 * i));
				}
				raw(b, sizeof(T));
				if (isLoading() && !hasError())
				{
					U u = 0;
					for (size_t i = 0; i < sizeof(T); ++i)
						u |= static_cast<U>(static_cast<U>(b[i]) << (8 * i));
					v = static_cast<T>(u);
				}
			}
			else if constexpr (std::is_floating_point_v<T>)
			{
				static_assert(sizeof(T) == 8 || sizeof(T) == 4);
				using U = std::conditional_t<sizeof(T) == 8, uint64, uint32>;
				U u = 0;
				std::memcpy(&u, &v, sizeof(T));
				value(u);
				if (isLoading() && !hasError())
					std::memcpy(&v, &u, sizeof(T));
			}
			else
			{
				static_assert(sizeof(T) == 0, "StateArchive: no serialization for this type (serialize its fields)");
			}
		}

		template<typename T, size_t N>
		void value(T (&values)[N])					{ for (T& v : values) value(v); }

		template<typename T, size_t N>
		void value(std::array<T, N>& values)		{ for (T& v : values) value(v); }

		void value(std::vector<uint8>& data)		{ byteVector(data); }

		template<typename T>
		void value(std::vector<T>& values)
		{
			uint32 count = static_cast<uint32>(values.size());
			value(count);
			if (isLoading())
			{
				if (hasError() || count > (1u << 24))
				{
					setError("bad element count");
					return;
				}
				values.assign(count, T());
			}
			for (T& v : values)
				value(v);
		}

		template<typename A, typename B>
		void value(std::pair<A, B>& pair)			{ value(pair.first);  value(pair.second); }

		void value(std::string& text);

	private:
		void raw(uint8* data, size_t size);

	private:
		std::vector<uint8>* mOutput = nullptr;
		const uint8* mInput = nullptr;
		size_t mInputSize = 0;
		size_t mPosition = 0;
		std::vector<size_t> mOpenChunks;		// writing: the size fields' offsets; reading: the chunks' ends
		uint32 mVersion = 0;
		std::string mError;
	};

}
