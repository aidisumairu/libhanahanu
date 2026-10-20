/*
*	A frame of the game's output image: 32-bit pixels 0x00RRGGBB, row by row.
*
*	The game draws into it; the platform window presents it scaled. Its size can change between frames.
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <algorithm>
#include <vector>


namespace hanahanu
{

	class Framebuffer
	{
	public:
		Framebuffer() = default;
		Framebuffer(int width, int height)  { resize(width, height); }

		void resize(int width, int height)
		{
			mWidth = width;
			mHeight = height;
			mPixels.assign(static_cast<size_t>(width) * height, 0);
		}

		int getWidth() const					{ return mWidth; }
		int getHeight() const					{ return mHeight; }
		uint32* getPixels()						{ return mPixels.data(); }
		const uint32* getPixels() const			{ return mPixels.data(); }
		uint32* getRow(int y)					{ return mPixels.data() + static_cast<size_t>(y) * mWidth; }
		const uint32* getRow(int y) const		{ return mPixels.data() + static_cast<size_t>(y) * mWidth; }

		void fill(uint32 color)  { std::fill(mPixels.begin(), mPixels.end(), color); }

		void fillRect(int x, int y, int width, int height, uint32 color)
		{
			const int x0 = std::max(x, 0);
			const int y0 = std::max(y, 0);
			const int x1 = std::min(x + width, mWidth);
			const int y1 = std::min(y + height, mHeight);
			if (x0 >= x1)
				return;			// (also a rectangle wholly outside the image)
			for (int row = y0; row < y1; ++row)
				std::fill(getRow(row) + x0, getRow(row) + x1, color);
		}

	private:
		int mWidth = 0;
		int mHeight = 0;
		std::vector<uint32> mPixels;
	};

}
