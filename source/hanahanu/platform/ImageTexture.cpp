/*
*	An image for the dev UI (see ImageTexture.h).
*/

#include "hanahanu/platform/ImageTexture.h"
#include "hanahanu/platform/Window.h"


namespace hanahanu::platform
{

	ImageTexture::~ImageTexture()
	{
		release();
	}

	bool ImageTexture::isValid() const
	{
		return 0 != mTexture && nullptr != mBackend && mGeneration == gpu::getGeneration();
	}

	void ImageTexture::release()
	{
		// A texture of a destroyed backend went with it
		if (isValid())
			mBackend->destroyTexture(mTexture);
		mTexture = 0;
		mBackend = nullptr;
		mWidth = 0;
		mHeight = 0;
	}

	bool ImageTexture::update(Window& window, const Framebuffer& image)
	{
		gpu::GpuBackend* backend = window.getBackend();
		if (nullptr == backend || image.getWidth() <= 0 || image.getHeight() <= 0)
			return false;
		if (!isValid() || backend != mBackend || mWidth != image.getWidth() || mHeight != image.getHeight())
		{
			release();
			mTexture = backend->createTexture(image.getWidth(), image.getHeight());
			if (0 == mTexture)
				return false;
			mBackend = backend;
			mGeneration = gpu::getGeneration();
			mWidth = image.getWidth();
			mHeight = image.getHeight();
		}
		return backend->updateTexture(mTexture, image);
	}

}
