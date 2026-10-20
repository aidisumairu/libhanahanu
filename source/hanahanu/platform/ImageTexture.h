/*
*	An image for the dev UI: a framebuffer uploaded to a texture of the window's graphics backend, shown with
*	ImGui::Image (getImGuiTextureId()). Dev tools only (VRAM tile sheets, layer views); the game image goes through
*	Window. A backend switch drops the texture (gpu::getGeneration()); the next update makes it again.
*/

#pragma once

#include "hanahanu/core/Framebuffer.h"


namespace hanahanu::platform
{

	class Window;

	namespace gpu
	{
		class GpuBackend;
	}

	class ImageTexture
	{
	public:
		ImageTexture() = default;
		~ImageTexture();
		ImageTexture(const ImageTexture&) = delete;
		ImageTexture& operator=(const ImageTexture&) = delete;

		// Uploads the image (the texture is recreated when the size or the backend changes); false without a backend
		bool update(Window& window, const Framebuffer& image);
		uint64 getImGuiTextureId() const		{ return mTexture; }
		int getWidth() const					{ return mWidth; }
		int getHeight() const					{ return mHeight; }

	private:
		bool isValid() const;
		void release();

	private:
		gpu::GpuBackend* mBackend = nullptr;
		uint32 mGeneration = 0;
		uint64 mTexture = 0;
		int mWidth = 0;
		int mHeight = 0;
	};

}
