/*
*	The graphics backends' common parts (see GpuBackend.h).
*/

#include "hanahanu/platform/gpu/GpuBackend.h"
#include "hanahanu/platform/Window.h"
#include "hanahanu/platform/gpu/OpenGlBackend.h"
#include "hanahanu/platform/gpu/SoftwareBackend.h"
#include "hanahanu/platform/gpu/VulkanBackend.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>


namespace hanahanu::platform::gpu
{

	namespace
	{
		const char* const BACKEND_NAMES[BACKEND_COUNT] = { "software", "opengl-software", "opengl", "vulkan" };
		std::atomic<uint32> gGeneration = 1;
	}

	const char* getBackendName(BackendType type)
	{
		return BACKEND_NAMES[static_cast<int>(type)];
	}

	std::optional<BackendType> findBackend(std::string_view name)
	{
		for (int i = 0; i < BACKEND_COUNT; ++i)
			if (name == BACKEND_NAMES[i])
				return static_cast<BackendType>(i);
		return std::nullopt;
	}

	uint64 getWindowFlags(BackendType type)
	{
		switch (type)
		{
			case BackendType::OpenGlSoftware:
			case BackendType::OpenGl:		return SDL_WINDOW_OPENGL;
			case BackendType::Vulkan:		return SDL_WINDOW_VULKAN;
			default:						return 0;
		}
	}

	std::optional<BackendType> getFallback(BackendType type)
	{
		switch (type)
		{
			case BackendType::Vulkan:			return BackendType::OpenGl;
			case BackendType::OpenGl:			return BackendType::OpenGlSoftware;
			case BackendType::OpenGlSoftware:	return BackendType::Software;
			default:							return std::nullopt;
		}
	}

	Rect computeGameRect(int outputWidth, int outputHeight, int imageWidth, int imageHeight, const Presentation& presentation)
	{
		Rect rect;
		if (presentation.mScaling == ScalingMode::Stretch || imageWidth <= 0 || imageHeight <= 0)
		{
			rect.mWidth = static_cast<float>(outputWidth);
			rect.mHeight = static_cast<float>(outputHeight);
			return rect;
		}

		// Pixel aspect (width of a pixel / its height)
		double pixelAspect = 1.0;
		switch (presentation.mAspect)
		{
			case AspectMode::Square:	pixelAspect = 1.0; break;
			case AspectMode::Tv:		pixelAspect = (4.0 / 3.0) / (static_cast<double>(imageWidth) / imageHeight); break;
			case AspectMode::Ntsc:		pixelAspect = (imageWidth >= 320) ? 32.0 / 35.0 : 8.0 / 7.0; break;	// H40 / H32
		}

		const double width = imageWidth * pixelAspect;
		const double height = imageHeight;
		double scale = std::min(outputWidth / width, outputHeight / height);
		if (presentation.mScaling == ScalingMode::Integer)
			scale = std::max(1.0, std::floor(scale));

		rect.mWidth = static_cast<float>(std::round(width * scale));
		rect.mHeight = static_cast<float>(std::round(height * scale));
		rect.mX = std::floor((outputWidth - rect.mWidth) * 0.5f);
		rect.mY = std::floor((outputHeight - rect.mHeight) * 0.5f);
		return rect;
	}

	uint32 getGeneration()
	{
		return gGeneration.load();
	}

	void advanceGeneration()
	{
		++gGeneration;
	}

	std::unique_ptr<GpuBackend> createBackend(BackendType type)
	{
		switch (type)
		{
			case BackendType::Software:			return std::make_unique<SoftwareBackend>();
			case BackendType::OpenGlSoftware:	return std::make_unique<OpenGlBackend>(BackendType::OpenGlSoftware);
			case BackendType::OpenGl:			return std::make_unique<OpenGlBackend>(BackendType::OpenGl);
			case BackendType::Vulkan:			return std::make_unique<VulkanBackend>();
			default:							return nullptr;
		}
	}

}
