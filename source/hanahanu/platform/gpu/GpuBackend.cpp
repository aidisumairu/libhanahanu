/*
*	The graphics backends' common parts (see GpuBackend.h).
*/

#include "hanahanu/platform/gpu/GpuBackend.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"
#include "hanahanu/platform/gpu/OpenGlBackend.h"
#include "hanahanu/platform/gpu/SoftwareBackend.h"
#include "hanahanu/platform/gpu/VulkanBackend.h"
#if defined(_WIN32)
#include "hanahanu/platform/gpu/D3d11Backend.h"
#include "hanahanu/platform/gpu/D3d12Backend.h"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <format>
#include <string_view>


namespace hanahanu::platform::gpu
{

	namespace
	{
		const char* const BACKEND_NAMES[BACKEND_COUNT] = { "software", "opengl-software", "opengl", "vulkan", "d3d11", "d3d12" };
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
			case BackendType::Direct3D12:		return BackendType::Direct3D11;
			case BackendType::Direct3D11:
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

	const char* getTierName(Tier tier)
	{
		static const char* const NAMES[4] = { "floor", "mid", "modern", "cutting" };
		return NAMES[size_t(tier) & 3];
	}

	bool isFloorForced()
	{
		const char* const value = SDL_getenv("HANAHANU_FORCE_FLOOR");
		return nullptr != value && value[0] != 0 && std::string_view(value) != "0";
	}

	std::string describeCaps(const BackendCaps& caps)
	{
		std::string text = std::string("tier ") + getTierName(caps.mTier) + (caps.mForcedFloor ? " (forced)" : "") + "; " + caps.mApi;
		const std::pair<const char*, bool> bits[] = { { "compute", caps.mComputeShaders }, { "timeline-sync", caps.mTimelineSync },
			{ "persistent-mapping", caps.mPersistentMapping }, { "bindless", caps.mBindless }, { "enhanced-barriers", caps.mEnhancedBarriers },
			{ "dynamic-rendering", caps.mDynamicRendering }, { "tearing", caps.mTearing }, { "cb-offsets", caps.mConstantBufferOffsets },
			{ "root-signature-1.1", caps.mRootSignature11 } };
		text += "; features:";
		for (const auto& [name, on] : bits)
			text += std::string(" ") + (on ? "+" : "-") + name;
		if (caps.mShaderModel != 0)
			text += std::format("; shader model {}.{}", caps.mShaderModel >> 4, caps.mShaderModel & 0xf);
		if (caps.mResourceBindingTier != 0)
			text += std::format("; resource binding tier {}", caps.mResourceBindingTier);
		return text;
	}

	void GpuBackend::checkBudget()
	{
		uint64 usage = 0;
		uint64 budget = 0;
		if (!getGpuMemory(usage, budget) || budget == 0)
			return;
		const bool over = usage > budget;
		if (over && !mOverBudget)
			HANAHANU_LOG_WARNING("{} backend: over the GPU memory budget ({:.1f} of {:.1f} MB)", getBackendName(getType()), usage / 1048576.0, budget / 1048576.0);
		else if (!over && mOverBudget)
			HANAHANU_LOG_INFO("{} backend: within the GPU memory budget again ({:.1f} of {:.1f} MB)", getBackendName(getType()), usage / 1048576.0, budget / 1048576.0);
		mOverBudget = over;
	}

	void GpuBackend::setCaps(BackendCaps caps, BackendCaps floor)
	{
		if (isFloorForced())
		{
			// What the floor has, the rest off: the paths without them run
			floor.mTier = Tier::Floor;
			floor.mApi = caps.mApi;
			floor.mForcedFloor = true;
			caps = std::move(floor);
		}
		mCaps = std::move(caps);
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
#if defined(_WIN32)
			case BackendType::Direct3D11:		return std::make_unique<D3d11Backend>();
			case BackendType::Direct3D12:		return std::make_unique<D3d12Backend>();
#endif
			default:							return nullptr;
		}
	}

}
