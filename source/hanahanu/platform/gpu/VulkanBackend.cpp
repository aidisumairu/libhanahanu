/*
*	The "vulkan" backend (see VulkanBackend.h).
*/

#include "hanahanu/platform/gpu/VulkanBackend.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>


namespace hanahanu::platform::gpu
{

	namespace
	{
		#include "hanahanu/platform/gpu/shaders/spirv/vulkan_quad.vert.h"
		#include "hanahanu/platform/gpu/shaders/spirv/vulkan_present.frag.h"

		struct PresentParameters
		{
			float mSize[2];
			int32 mPixelArt;
			int32 mOverlayOn;
			int32 mShader;
			int32 mRotation;		// (also the quad's: VERTEX | FRAGMENT)
			int32 mUnused[2];
		};

		// A rectangle in the window's coordinates (width × height) into the swapchain's, turned `rotation` quarter turns clockwise
		Rect rotateRect(const Rect& rect, int rotation, float width, float height)
		{
			switch (rotation)
			{
				case 1:		return { height - rect.mY - rect.mHeight, rect.mX, rect.mHeight, rect.mWidth };
				case 2:		return { width - rect.mX - rect.mWidth, height - rect.mY - rect.mHeight, rect.mWidth, rect.mHeight };
				case 3:		return { rect.mY, width - rect.mX - rect.mWidth, rect.mHeight, rect.mWidth };
				default:	return rect;
			}
		}

		const VkDeviceSize STAGING_SIZE = 4 * 1024 * 1024;

		const char* resultName(VkResult result)
		{
			switch (result)
			{
				case VK_ERROR_OUT_OF_HOST_MEMORY:			return "out of host memory";
				case VK_ERROR_OUT_OF_DEVICE_MEMORY:			return "out of device memory";
				case VK_ERROR_INITIALIZATION_FAILED:		return "initialization failed";
				case VK_ERROR_DEVICE_LOST:					return "device lost";
				case VK_ERROR_EXTENSION_NOT_PRESENT:		return "extension not present";
				case VK_ERROR_INCOMPATIBLE_DRIVER:			return "incompatible driver";
				case VK_ERROR_SURFACE_LOST_KHR:				return "surface lost";
				case VK_ERROR_OUT_OF_DATE_KHR:				return "out of date";
				default:									return "error";
			}
		}

		std::string fail(const char* what, VkResult result)
		{
			return std::format("{}: {} ({})", what, resultName(result), int(result));
		}

		void imguiCheck(VkResult result)
		{
			if (result != VK_SUCCESS)
				HANAHANU_LOG_WARNING("ImGui Vulkan: {}", resultName(result));
		}
	}

	bool VulkanBackend::create(SDL_Window* window, bool vsync)
	{
		mWindow = window;
		mVSync = vsync;
		std::string error;
		if (!createDevice(&error) || !createSwapchain(&error) || !createPipelines(&error))
		{
			HANAHANU_LOG_WARNING("vulkan backend: {}", error);
			destroy();
			return false;
		}
		return true;
	}

	bool VulkanBackend::createDevice(std::string* outError)
	{
		if (!mVk.loadGlobal(outError))
			return false;
		uint32 instanceVersion = VK_API_VERSION_1_0;
		if (nullptr != mVk.vkEnumerateInstanceVersion)
			mVk.vkEnumerateInstanceVersion(&instanceVersion);
		if (instanceVersion < VK_API_VERSION_1_1)
		{
			*outError = "Vulkan 1.1 needed (the loader has 1.0)";
			return false;
		}

		Uint32 extensionCount = 0;
		const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);
		if (nullptr == extensions)
		{
			*outError = std::string("no surface extensions: ") + SDL_GetError();
			return false;
		}
		// SDL's surface extensions, and VK_EXT_debug_utils where the loader has it (the markers, docs/GRAPHICS_BACKENDS.md 2.5)
		std::vector<const char*> instanceExtensions(extensions, extensions + extensionCount);
		uint32 availableCount = 0;
		if (nullptr != mVk.vkEnumerateInstanceExtensionProperties)
			mVk.vkEnumerateInstanceExtensionProperties(nullptr, &availableCount, nullptr);
		std::vector<VkExtensionProperties> availableInstance(availableCount);
		if (availableCount > 0)
			mVk.vkEnumerateInstanceExtensionProperties(nullptr, &availableCount, availableInstance.data());
		mDebugUtils = std::any_of(availableInstance.begin(), availableInstance.end(),
			[](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0; });
		if (mDebugUtils)
			instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		VkApplicationInfo application { VK_STRUCTURE_TYPE_APPLICATION_INFO };
		const char* name = SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING);
		application.pApplicationName = (nullptr != name) ? name : "libhanahanu";
		application.pEngineName = "libhanahanu";
		application.apiVersion = VK_API_VERSION_1_3;		// (written against; a 1.1 loader takes any version)
		VkInstanceCreateInfo instanceInfo { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
		instanceInfo.pApplicationInfo = &application;
		instanceInfo.enabledExtensionCount = uint32(instanceExtensions.size());
		instanceInfo.ppEnabledExtensionNames = instanceExtensions.data();
		if (const VkResult result = mVk.vkCreateInstance(&instanceInfo, nullptr, &mInstance); result != VK_SUCCESS)
		{
			*outError = fail("vkCreateInstance", result);
			return false;
		}
		if (!mVk.loadInstance(mInstance, outError))
			return false;
		mDebugUtils = mDebugUtils && nullptr != mVk.vkCmdBeginDebugUtilsLabelEXT && nullptr != mVk.vkCmdEndDebugUtilsLabelEXT;
		if (!SDL_Vulkan_CreateSurface(mWindow, mInstance, nullptr, &mSurface))
		{
			*outError = std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError();
			return false;
		}

		// A device with Vulkan 1.1, a queue that draws and presents, and swapchains; a discrete GPU first
		uint32 deviceCount = 0;
		mVk.vkEnumeratePhysicalDevices(mInstance, &deviceCount, nullptr);
		std::vector<VkPhysicalDevice> devices(deviceCount);
		mVk.vkEnumeratePhysicalDevices(mInstance, &deviceCount, devices.data());
		int bestScore = -1;
		VkPhysicalDeviceProperties chosen {};
		for (VkPhysicalDevice device : devices)
		{
			VkPhysicalDeviceProperties properties;
			mVk.vkGetPhysicalDeviceProperties(device, &properties);
			if (properties.apiVersion < VK_API_VERSION_1_1)
				continue;
			uint32 extensionTotal = 0;
			mVk.vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionTotal, nullptr);
			std::vector<VkExtensionProperties> deviceExtensions(extensionTotal);
			mVk.vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionTotal, deviceExtensions.data());
			const bool swapchain = std::any_of(deviceExtensions.begin(), deviceExtensions.end(),
				[](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0; });
			if (!swapchain)
				continue;
			uint32 familyCount = 0;
			mVk.vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, nullptr);
			std::vector<VkQueueFamilyProperties> families(familyCount);
			mVk.vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, families.data());
			for (uint32 i = 0; i < familyCount; ++i)
			{
				VkBool32 presents = VK_FALSE;
				mVk.vkGetPhysicalDeviceSurfaceSupportKHR(device, i, mSurface, &presents);
				if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !presents)
					continue;
				const int score = (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 2
					: (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) ? 1 : 0;
				if (score > bestScore)
				{
					bestScore = score;
					mPhysicalDevice = device;
					mQueueFamily = i;
					chosen = properties;
				}
				break;
			}
		}
		if (VK_NULL_HANDLE == mPhysicalDevice)
		{
			*outError = "no device with Vulkan 1.1, swapchains and a queue that presents to the window";
			return false;
		}

		// The capabilities (docs/GRAPHICS_BACKENDS.md 2.1, 6.1 - 6.3): the version used, the features queried, the tier
		const uint32 version = std::min<uint32>(VK_API_VERSION_1_3,
			VK_MAKE_API_VERSION(0, VK_API_VERSION_MAJOR(chosen.apiVersion), VK_API_VERSION_MINOR(chosen.apiVersion), 0));
		uint32 extensionTotal = 0;
		mVk.vkEnumerateDeviceExtensionProperties(mPhysicalDevice, nullptr, &extensionTotal, nullptr);
		std::vector<VkExtensionProperties> available(extensionTotal);
		mVk.vkEnumerateDeviceExtensionProperties(mPhysicalDevice, nullptr, &extensionTotal, available.data());
		const auto hasExtension = [&available](const char* name)
		{
			return std::any_of(available.begin(), available.end(), [name](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
		};
		VkPhysicalDeviceVulkan12Features features12 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
		VkPhysicalDeviceVulkan13Features features13 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
		VkPhysicalDeviceDynamicRenderingFeaturesKHR dynamicRendering { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
		VkPhysicalDeviceSynchronization2FeaturesKHR synchronization2 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR };
		VkPhysicalDeviceFeatures2 features { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
		// (each struct only where the device's version has it; the extensions' on 1.2 only: dynamic rendering needs 1.2's
		// render pass 2, synchronization2 is core from 1.3)
		const bool dynamicRenderingExtension = version == VK_API_VERSION_1_2 && hasExtension(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
		const bool synchronization2Extension = version == VK_API_VERSION_1_2 && hasExtension(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
		void** tail = &features.pNext;
		const auto chain = [&tail](auto& next) { *tail = &next; tail = &next.pNext; };
		if (version >= VK_API_VERSION_1_2)
			chain(features12);
		if (version >= VK_API_VERSION_1_3)
			chain(features13);
		if (dynamicRenderingExtension)
			chain(dynamicRendering);
		if (synchronization2Extension)
			chain(synchronization2);
		mVk.vkGetPhysicalDeviceFeatures2(mPhysicalDevice, &features);
		uint32 modeCount = 0;
		mVk.vkGetPhysicalDeviceSurfacePresentModesKHR(mPhysicalDevice, mSurface, &modeCount, nullptr);
		std::vector<VkPresentModeKHR> modes(modeCount);
		mVk.vkGetPhysicalDeviceSurfacePresentModesKHR(mPhysicalDevice, mSurface, &modeCount, modes.data());
		BackendCaps caps;
		caps.mDynamicRendering = (version >= VK_API_VERSION_1_3) ? features13.dynamicRendering == VK_TRUE
			: dynamicRenderingExtension && dynamicRendering.dynamicRendering == VK_TRUE;
		caps.mPersistentMapping = true;			// (host-visible memory, mapped once)
		caps.mTearing = std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != modes.end();
		caps.mShaderModel = 0x13;				// SPIR-V 1.3 (built for vulkan1.1)
		// Timeline semaphores (1.2 core) for the frames' sync, synchronization2 (1.3 core, or its extension on 1.2) for the
		// barriers and submissions (docs/GRAPHICS_BACKENDS.md 2.3, 6.4). Shortcut: descriptor indexing is queried, not used
		// (descriptor sets: the floor's path)
		caps.mTimelineSync = version >= VK_API_VERSION_1_2 && features12.timelineSemaphore == VK_TRUE;
		caps.mEnhancedBarriers = (version >= VK_API_VERSION_1_3) ? features13.synchronization2 == VK_TRUE
			: synchronization2Extension && synchronization2.synchronization2 == VK_TRUE;
		caps.mTier = (caps.mDynamicRendering && caps.mTimelineSync && caps.mEnhancedBarriers) ? Tier::Modern
			: caps.mDynamicRendering ? Tier::Mid : Tier::Floor;
		// The memory budget (docs/GRAPHICS_BACKENDS.md 6.4; VMA reads it through 1.1's vkGetPhysicalDeviceMemoryProperties2)
		mMemoryBudget = hasExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
		caps.mApi = std::format("Vulkan {}.{} used (instance 1.3, device {}.{}.{}); available: descriptor indexing {}; debug utils {}; memory budget {}",
			VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version), VK_API_VERSION_MAJOR(chosen.apiVersion),
			VK_API_VERSION_MINOR(chosen.apiVersion), VK_API_VERSION_PATCH(chosen.apiVersion), features12.descriptorIndexing ? "yes" : "no",
			mDebugUtils ? "yes" : "no", mMemoryBudget ? "yes" : "no");
		BackendCaps floor;						// Vulkan 1.1: render passes, fences
		floor.mPersistentMapping = true;
		floor.mShaderModel = 0x13;
		setCaps(std::move(caps), std::move(floor));

		// Only what's used enabled (and with HANAHANU_FORCE_FLOOR none: mCaps is the floor's)
		VkPhysicalDeviceVulkan12Features enable12 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
		VkPhysicalDeviceVulkan13Features enable13 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
		VkPhysicalDeviceDynamicRenderingFeaturesKHR enableDynamicRendering { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
		VkPhysicalDeviceSynchronization2FeaturesKHR enableSynchronization2 { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR };
		std::vector<const char*> deviceExtensions = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
		if (mMemoryBudget)
			deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
		void* enabled = nullptr;
		void** enabledTail = &enabled;
		const auto enable = [&enabledTail](auto& next) { *enabledTail = &next; enabledTail = &next.pNext; };
		if (mCaps.mTimelineSync)
		{
			enable12.timelineSemaphore = VK_TRUE;
			enable(enable12);
		}
		if (version >= VK_API_VERSION_1_3 && (mCaps.mDynamicRendering || mCaps.mEnhancedBarriers))
		{
			enable13.dynamicRendering = mCaps.mDynamicRendering ? VK_TRUE : VK_FALSE;
			enable13.synchronization2 = mCaps.mEnhancedBarriers ? VK_TRUE : VK_FALSE;
			enable(enable13);
		}
		if (version < VK_API_VERSION_1_3 && mCaps.mDynamicRendering)
		{
			enableDynamicRendering.dynamicRendering = VK_TRUE;
			enable(enableDynamicRendering);
			deviceExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
		}
		if (version < VK_API_VERSION_1_3 && mCaps.mEnhancedBarriers)
		{
			enableSynchronization2.synchronization2 = VK_TRUE;
			enable(enableSynchronization2);
			deviceExtensions.push_back(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
		}

		const float priority = 1.0f;
		VkDeviceQueueCreateInfo queueInfo { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
		queueInfo.queueFamilyIndex = mQueueFamily;
		queueInfo.queueCount = 1;
		queueInfo.pQueuePriorities = &priority;
		// Anisotropic filtering (1.0 core, at the floor too): an extension's samplers may ask for it
		VkPhysicalDeviceFeatures enable10 = {};
		enable10.samplerAnisotropy = features.features.samplerAnisotropy;
		mMaxAnisotropy = enable10.samplerAnisotropy ? chosen.limits.maxSamplerAnisotropy : 1.0f;
		VkDeviceCreateInfo deviceInfo { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
		deviceInfo.pNext = enabled;
		deviceInfo.pEnabledFeatures = &enable10;
		deviceInfo.queueCreateInfoCount = 1;
		deviceInfo.pQueueCreateInfos = &queueInfo;
		deviceInfo.enabledExtensionCount = uint32(deviceExtensions.size());
		deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
		if (const VkResult result = mVk.vkCreateDevice(mPhysicalDevice, &deviceInfo, nullptr, &mDevice); result != VK_SUCCESS)
		{
			*outError = fail("vkCreateDevice", result);
			return false;
		}
		if (!mVk.loadDevice(mDevice, outError))
			return false;
		mVk.loadOptionalDevice(mDevice, version >= VK_API_VERSION_1_3, version >= VK_API_VERSION_1_2);

		VmaVulkanFunctions allocatorFunctions {};
		allocatorFunctions.vkGetInstanceProcAddr = mVk.vkGetInstanceProcAddr;
		allocatorFunctions.vkGetDeviceProcAddr = mVk.vkGetDeviceProcAddr;
		VmaAllocatorCreateInfo allocatorInfo {};
		allocatorInfo.flags = VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT		// (one thread draws)
			| (mMemoryBudget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0);
		allocatorInfo.physicalDevice = mPhysicalDevice;
		allocatorInfo.device = mDevice;
		allocatorInfo.instance = mInstance;
		allocatorInfo.vulkanApiVersion = version;
		allocatorInfo.pVulkanFunctions = &allocatorFunctions;
		if (const VkResult result = vmaCreateAllocator(&allocatorInfo, &mAllocator); result != VK_SUCCESS)
		{
			*outError = fail("vmaCreateAllocator", result);
			return false;
		}
		mVk.vkGetDeviceQueue(mDevice, mQueueFamily, 0, &mQueue);
		// Timestamps, where the queue has them
		uint32 familyTotal = 0;
		mVk.vkGetPhysicalDeviceQueueFamilyProperties(mPhysicalDevice, &familyTotal, nullptr);
		std::vector<VkQueueFamilyProperties> familyProperties(familyTotal);
		mVk.vkGetPhysicalDeviceQueueFamilyProperties(mPhysicalDevice, &familyTotal, familyProperties.data());
		if (familyProperties[mQueueFamily].timestampValidBits > 0 && chosen.limits.timestampPeriod > 0.0f)
		{
			VkQueryPoolCreateInfo queryInfo { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
			queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
			queryInfo.queryCount = SLOT_COUNT * 2;
			if (mVk.vkCreateQueryPool(mDevice, &queryInfo, nullptr, &mQueryPool) == VK_SUCCESS)
				mTimestampPeriod = chosen.limits.timestampPeriod;
		}
		mDescription = std::format("Vulkan {}.{}.{} ({})", VK_API_VERSION_MAJOR(chosen.apiVersion), VK_API_VERSION_MINOR(chosen.apiVersion),
			VK_API_VERSION_PATCH(chosen.apiVersion), chosen.deviceName);

		VkCommandPoolCreateInfo poolInfo { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
		poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		poolInfo.queueFamilyIndex = mQueueFamily;
		if (const VkResult result = mVk.vkCreateCommandPool(mDevice, &poolInfo, nullptr, &mCommandPool); result != VK_SUCCESS)
		{
			*outError = fail("vkCreateCommandPool", result);
			return false;
		}
		// The frames' sync: one timeline semaphore from 0, else a fence per slot (made signalled)
		if (mCaps.mTimelineSync)
		{
			VkSemaphoreTypeCreateInfo typeInfo { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
			typeInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
			VkSemaphoreCreateInfo timelineInfo { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			timelineInfo.pNext = &typeInfo;
			if (nullptr == mVk.vkWaitSemaphores || mVk.vkCreateSemaphore(mDevice, &timelineInfo, nullptr, &mTimeline) != VK_SUCCESS)
			{
				*outError = "can't create the timeline semaphore";
				return false;
			}
			mTimelineNext = 0;
		}
		for (Slot& slot : mSlots)
		{
			VkCommandBufferAllocateInfo allocateInfo { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
			allocateInfo.commandPool = mCommandPool;
			allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			allocateInfo.commandBufferCount = 1;
			VkSemaphoreCreateInfo semaphoreInfo { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			VkFenceCreateInfo fenceInfo { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
			fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
			if (mVk.vkAllocateCommandBuffers(mDevice, &allocateInfo, &slot.mCommands) != VK_SUCCESS
				|| mVk.vkAllocateCommandBuffers(mDevice, &allocateInfo, &slot.mUploads) != VK_SUCCESS
				|| mVk.vkCreateSemaphore(mDevice, &semaphoreInfo, nullptr, &slot.mImageAvailable) != VK_SUCCESS
				|| (!mCaps.mTimelineSync && mVk.vkCreateFence(mDevice, &fenceInfo, nullptr, &slot.mFence) != VK_SUCCESS)
				|| !createBuffer(slot.mStaging, STAGING_SIZE, VK_BUFFER_USAGE_TRANSFER_SRC_BIT))
			{
				*outError = "can't create the frame resources";
				return false;
			}
		}
		return true;
	}

	bool VulkanBackend::createSwapchain(std::string* outError)
	{
		VkSurfaceCapabilitiesKHR capabilities;
		mVk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(mPhysicalDevice, mSurface, &capabilities);
		int width = 0;
		int height = 0;
		SDL_GetWindowSizeInPixels(mWindow, &width, &height);
		VkExtent2D extent = capabilities.currentExtent;
		if (extent.width == UINT32_MAX)
		{
			extent.width = std::clamp(uint32(std::max(width, 0)), capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
			extent.height = std::clamp(uint32(std::max(height, 0)), capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
		}
		if (extent.width == 0 || extent.height == 0)
		{
			mSwapchainDirty = true;		// minimized: made when the window has a size again
			return true;
		}

		// Pre-rotation (Android, the GPU guides): the swapchain the panel's way round, drawn turned by currentTransform
		// so the compositor needn't turn it. The extent taken the window's way round whichever way it's reported
		int rotation = 0;
		switch (capabilities.currentTransform)
		{
			case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:	rotation = 1; break;
			case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:	rotation = 2; break;
			case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:	rotation = 3; break;
			default: break;
		}
		if ((extent.width > extent.height) != (width > height))
			std::swap(extent.width, extent.height);
		const VkExtent2D output = extent;
		if (rotation & 1)
			std::swap(extent.width, extent.height);

		if (VK_FORMAT_UNDEFINED == mSwapchainFormat)
		{
			// 8-bit UNORM (no sRGB conversion: the colours as the software renderer's)
			uint32 formatCount = 0;
			mVk.vkGetPhysicalDeviceSurfaceFormatsKHR(mPhysicalDevice, mSurface, &formatCount, nullptr);
			std::vector<VkSurfaceFormatKHR> formats(formatCount);
			mVk.vkGetPhysicalDeviceSurfaceFormatsKHR(mPhysicalDevice, mSurface, &formatCount, formats.data());
			for (const VkFormat wanted : { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM })
				for (const VkSurfaceFormatKHR& format : formats)
					if (VK_FORMAT_UNDEFINED == mSwapchainFormat && format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
						mSwapchainFormat = wanted;
			if (VK_FORMAT_UNDEFINED == mSwapchainFormat)
			{
				*outError = "the surface has no 8-bit UNORM format";
				return false;
			}
		}

		uint32 modeCount = 0;
		mVk.vkGetPhysicalDeviceSurfacePresentModesKHR(mPhysicalDevice, mSurface, &modeCount, nullptr);
		std::vector<VkPresentModeKHR> modes(modeCount);
		mVk.vkGetPhysicalDeviceSurfacePresentModesKHR(mPhysicalDevice, mSurface, &modeCount, modes.data());
		VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
		if (!mVSync)
		{
			for (const VkPresentModeKHR wanted : { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR })
				if (mode == VK_PRESENT_MODE_FIFO_KHR && std::find(modes.begin(), modes.end(), wanted) != modes.end())
					mode = wanted;
		}

		uint32 imageCount = capabilities.minImageCount + 1;
		if (capabilities.maxImageCount > 0)
			imageCount = std::min(imageCount, capabilities.maxImageCount);
		mSwapchainReadable = (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
		VkSwapchainCreateInfoKHR info { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
		info.surface = mSurface;
		info.minImageCount = imageCount;
		info.imageFormat = mSwapchainFormat;
		info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
		info.imageExtent = extent;
		info.imageArrayLayers = 1;
		info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (mSwapchainReadable ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
		info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
		info.preTransform = capabilities.currentTransform;
		info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
		info.presentMode = mode;
		info.clipped = VK_TRUE;
		info.oldSwapchain = mSwapchain;
		VkSwapchainKHR swapchain = VK_NULL_HANDLE;
		const VkResult result = mVk.vkCreateSwapchainKHR(mDevice, &info, nullptr, &swapchain);
		destroySwapchain();
		if (result != VK_SUCCESS)
		{
			*outError = fail("vkCreateSwapchainKHR", result);
			return false;
		}
		mSwapchain = swapchain;
		mExtent = extent;
		mOutput = output;
		mRotation = rotation;
		mMinImageCount = imageCount;

		uint32 count = 0;
		mVk.vkGetSwapchainImagesKHR(mDevice, mSwapchain, &count, nullptr);
		mSwapchainImages.resize(count);
		mVk.vkGetSwapchainImagesKHR(mDevice, mSwapchain, &count, mSwapchainImages.data());

		// The floor's present pass (dynamic rendering needs none)
		if (VK_NULL_HANDLE == mPresentPass && !mCaps.mDynamicRendering)
		{
			VkAttachmentDescription attachment {};
			attachment.format = mSwapchainFormat;
			attachment.samples = VK_SAMPLE_COUNT_1_BIT;
			attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			VkAttachmentReference reference { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
			VkSubpassDescription subpass {};
			subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
			subpass.colorAttachmentCount = 1;
			subpass.pColorAttachments = &reference;
			VkSubpassDependency dependency {};
			dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
			dependency.dstSubpass = 0;
			dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			VkRenderPassCreateInfo passInfo { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
			passInfo.attachmentCount = 1;
			passInfo.pAttachments = &attachment;
			passInfo.subpassCount = 1;
			passInfo.pSubpasses = &subpass;
			passInfo.dependencyCount = 1;
			passInfo.pDependencies = &dependency;
			if (const VkResult passResult = mVk.vkCreateRenderPass(mDevice, &passInfo, nullptr, &mPresentPass); passResult != VK_SUCCESS)
			{
				*outError = fail("vkCreateRenderPass", passResult);
				return false;
			}
		}

		VkSemaphoreCreateInfo semaphoreInfo { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
		for (VkImage image : mSwapchainImages)
		{
			VkImageViewCreateInfo viewInfo { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			viewInfo.image = image;
			viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
			viewInfo.format = mSwapchainFormat;
			viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			VkImageView view = VK_NULL_HANDLE;
			mVk.vkCreateImageView(mDevice, &viewInfo, nullptr, &view);
			mSwapchainViews.push_back(view);
			if (VK_NULL_HANDLE != mPresentPass)
			{
				VkFramebufferCreateInfo framebufferInfo { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
				framebufferInfo.renderPass = mPresentPass;
				framebufferInfo.attachmentCount = 1;
				framebufferInfo.pAttachments = &view;
				framebufferInfo.width = extent.width;
				framebufferInfo.height = extent.height;
				framebufferInfo.layers = 1;
				VkFramebuffer framebuffer = VK_NULL_HANDLE;
				mVk.vkCreateFramebuffer(mDevice, &framebufferInfo, nullptr, &framebuffer);
				mSwapchainFramebuffers.push_back(framebuffer);
			}
			VkSemaphore semaphore = VK_NULL_HANDLE;
			mVk.vkCreateSemaphore(mDevice, &semaphoreInfo, nullptr, &semaphore);
			mRenderFinished.push_back(semaphore);
		}
		if (mImGui)
			ImGui_ImplVulkan_SetMinImageCount(mMinImageCount);
		mSwapchainDirty = false;
		return true;
	}

	void VulkanBackend::destroySwapchain()
	{
		for (VkFramebuffer framebuffer : mSwapchainFramebuffers)
			mVk.vkDestroyFramebuffer(mDevice, framebuffer, nullptr);
		for (VkImageView view : mSwapchainViews)
			mVk.vkDestroyImageView(mDevice, view, nullptr);
		for (VkSemaphore semaphore : mRenderFinished)
			mVk.vkDestroySemaphore(mDevice, semaphore, nullptr);
		mSwapchainFramebuffers.clear();
		mSwapchainViews.clear();
		mRenderFinished.clear();
		mSwapchainImages.clear();
		if (VK_NULL_HANDLE != mSwapchain)
			mVk.vkDestroySwapchainKHR(mDevice, mSwapchain, nullptr);
		mSwapchain = VK_NULL_HANDLE;
	}

	bool VulkanBackend::createPipelines(std::string* outError)
	{
		// Samplers
		VkSamplerCreateInfo samplerInfo { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
		samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		samplerInfo.magFilter = VK_FILTER_NEAREST;
		samplerInfo.minFilter = VK_FILTER_NEAREST;
		mVk.vkCreateSampler(mDevice, &samplerInfo, nullptr, &mNearest);
		samplerInfo.magFilter = VK_FILTER_LINEAR;
		samplerInfo.minFilter = VK_FILTER_LINEAR;
		mVk.vkCreateSampler(mDevice, &samplerInfo, nullptr, &mLinear);

		// Descriptor set layouts, pipeline layouts
		const auto makeSetLayout = [this](uint32 count, VkDescriptorSetLayout& layout)
		{
			std::vector<VkDescriptorSetLayoutBinding> bindings(count);
			for (uint32 i = 0; i < count; ++i)
				bindings[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
			VkDescriptorSetLayoutCreateInfo info { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			info.bindingCount = count;
			info.pBindings = bindings.data();
			return mVk.vkCreateDescriptorSetLayout(mDevice, &info, nullptr, &layout) == VK_SUCCESS;
		};
		const auto makeLayout = [this](VkDescriptorSetLayout setLayout, uint32 pushSize, VkPipelineLayout& layout)
		{
			VkPushConstantRange range { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, pushSize };
			VkPipelineLayoutCreateInfo info { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			info.setLayoutCount = 1;
			info.pSetLayouts = &setLayout;
			info.pushConstantRangeCount = 1;
			info.pPushConstantRanges = &range;
			return mVk.vkCreatePipelineLayout(mDevice, &info, nullptr, &layout) == VK_SUCCESS;
		};
		if (!makeSetLayout(2, mPresentSetLayout) || !makeLayout(mPresentSetLayout, sizeof(PresentParameters), mPresentLayout))
		{
			*outError = "can't create the pipeline layouts";
			return false;
		}

		// Pipelines
		const VkShaderModule presentFragment = createShaderModule(SPIRV_VULKAN_PRESENT_FRAG, sizeof(SPIRV_VULKAN_PRESENT_FRAG));
		const bool pipelines = VK_NULL_HANDLE != presentFragment && createQuadPipeline(presentFragment, mPresentLayout, mPresentPass, mPresentPipeline, mSwapchainFormat);
		if (VK_NULL_HANDLE != presentFragment)
			mVk.vkDestroyShaderModule(mDevice, presentFragment, nullptr);
		if (!pipelines)
		{
			*outError = "can't create the pipelines";
			return false;
		}

		// Descriptor sets: the present pass's, per source (the uploaded image, an extension's texture) and filter
		VkDescriptorPoolSize poolSize { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 2 };
		VkDescriptorPoolCreateInfo poolInfo { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
		poolInfo.maxSets = 4;
		poolInfo.poolSizeCount = 1;
		poolInfo.pPoolSizes = &poolSize;
		if (mVk.vkCreateDescriptorPool(mDevice, &poolInfo, nullptr, &mDescriptorPool) != VK_SUCCESS)
		{
			*outError = "can't create the descriptor pool";
			return false;
		}
		VkDescriptorSetLayout layouts[4] = { mPresentSetLayout, mPresentSetLayout, mPresentSetLayout, mPresentSetLayout };
		VkDescriptorSetAllocateInfo allocateInfo { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
		allocateInfo.descriptorPool = mDescriptorPool;
		allocateInfo.descriptorSetCount = 4;
		allocateInfo.pSetLayouts = layouts;
		if (mVk.vkAllocateDescriptorSets(mDevice, &allocateInfo, &mPresentSets[0][0]) != VK_SUCCESS)
		{
			*outError = "can't allocate the descriptor sets";
			return false;
		}

		// The images every set needs, small until the first upload
		if (!createTexture(mDummy, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, Kind::Data) || !createBuffer(mReadback, 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT))
		{
			*outError = "can't create the images";
			return false;
		}
		const uint8 zero[16] = {};
		copyToTexture(mDummy, zero, 4);
		submitAndWait();
		updateDescriptors();
		return true;
	}

	VkShaderModule VulkanBackend::createShaderModule(const uint32_t* code, size_t size)
	{
		VkShaderModuleCreateInfo info { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
		info.codeSize = size;
		info.pCode = code;
		VkShaderModule module = VK_NULL_HANDLE;
		mVk.vkCreateShaderModule(mDevice, &info, nullptr, &module);
		return module;
	}

	bool VulkanBackend::createQuadPipeline(VkShaderModule fragment, VkPipelineLayout layout, VkRenderPass pass, VkPipeline& pipeline, VkFormat format)
	{
		const VkShaderModule vertex = createShaderModule(SPIRV_VULKAN_QUAD_VERT, sizeof(SPIRV_VULKAN_QUAD_VERT));
		if (VK_NULL_HANDLE == vertex)
			return false;
		VkPipelineShaderStageCreateInfo stages[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
		stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		stages[0].module = vertex;
		stages[0].pName = "main";
		stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		stages[1].module = fragment;
		stages[1].pName = "main";
		VkPipelineVertexInputStateCreateInfo vertexInput { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
		VkPipelineInputAssemblyStateCreateInfo assembly { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
		assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
		VkPipelineViewportStateCreateInfo viewport { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
		viewport.viewportCount = 1;
		viewport.scissorCount = 1;
		VkPipelineRasterizationStateCreateInfo raster { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
		raster.polygonMode = VK_POLYGON_MODE_FILL;
		raster.cullMode = VK_CULL_MODE_NONE;
		raster.lineWidth = 1.0f;
		VkPipelineMultisampleStateCreateInfo multisample { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
		multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineColorBlendAttachmentState blendAttachment {};
		blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		VkPipelineColorBlendStateCreateInfo blend { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
		blend.attachmentCount = 1;
		blend.pAttachments = &blendAttachment;
		const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
		VkPipelineDynamicStateCreateInfo dynamic { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
		dynamic.dynamicStateCount = 2;
		dynamic.pDynamicStates = dynamicStates;
		VkGraphicsPipelineCreateInfo info { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
		info.stageCount = 2;
		info.pStages = stages;
		info.pVertexInputState = &vertexInput;
		info.pInputAssemblyState = &assembly;
		info.pViewportState = &viewport;
		info.pRasterizationState = &raster;
		info.pMultisampleState = &multisample;
		info.pColorBlendState = &blend;
		info.pDynamicState = &dynamic;
		info.layout = layout;
		info.renderPass = pass;
		VkPipelineRenderingCreateInfo rendering { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachmentFormats = &format;
		if (VK_NULL_HANDLE == pass)
			info.pNext = &rendering;
		const bool created = mVk.vkCreateGraphicsPipelines(mDevice, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline) == VK_SUCCESS;
		mVk.vkDestroyShaderModule(mDevice, vertex, nullptr);
		return created;
	}

	void VulkanBackend::destroy()
	{
		if (VK_NULL_HANDLE != mDevice)
		{
			mVk.vkDeviceWaitIdle(mDevice);
			destroyExtension();
			if (mImGui)
				stopImGui();
			for (auto& [id, texture] : mDevTextures)
				destroyTexture(texture);
			mDevTextures.clear();
			for (Texture& texture : mDeferredTextures)
				destroyTexture(texture);
			mDeferredTextures.clear();
			mDeferredIds.clear();
			for (Texture* texture : { &mImage, &mOverlay, &mDummy })
				destroyTexture(*texture);
			destroyBuffer(mReadback);
			if (VK_NULL_HANDLE != mDescriptorPool)
				mVk.vkDestroyDescriptorPool(mDevice, mDescriptorPool, nullptr);
			if (VK_NULL_HANDLE != mPresentPipeline)
				mVk.vkDestroyPipeline(mDevice, mPresentPipeline, nullptr);
			if (VK_NULL_HANDLE != mPresentLayout)
				mVk.vkDestroyPipelineLayout(mDevice, mPresentLayout, nullptr);
			if (VK_NULL_HANDLE != mPresentSetLayout)
				mVk.vkDestroyDescriptorSetLayout(mDevice, mPresentSetLayout, nullptr);
			for (VkSampler sampler : { mNearest, mLinear })
				if (VK_NULL_HANDLE != sampler)
					mVk.vkDestroySampler(mDevice, sampler, nullptr);
			if (VK_NULL_HANDLE != mPresentPass)
				mVk.vkDestroyRenderPass(mDevice, mPresentPass, nullptr);
			destroySwapchain();
			for (Slot& slot : mSlots)
			{
				destroyBuffer(slot.mStaging);
				if (VK_NULL_HANDLE != slot.mImageAvailable)
					mVk.vkDestroySemaphore(mDevice, slot.mImageAvailable, nullptr);
				if (VK_NULL_HANDLE != slot.mFence)
					mVk.vkDestroyFence(mDevice, slot.mFence, nullptr);
				slot = Slot();
			}
			if (VK_NULL_HANDLE != mTimeline)
				mVk.vkDestroySemaphore(mDevice, mTimeline, nullptr);
			mTimeline = VK_NULL_HANDLE;
			mTimelineNext = 0;
			if (VK_NULL_HANDLE != mCommandPool)
				mVk.vkDestroyCommandPool(mDevice, mCommandPool, nullptr);
			if (VK_NULL_HANDLE != mQueryPool)
				mVk.vkDestroyQueryPool(mDevice, mQueryPool, nullptr);
			mQueryPool = VK_NULL_HANDLE;
			mTimed = {};
			mGpuMs = -1.0;
			if (nullptr != mAllocator)
				vmaDestroyAllocator(mAllocator);
			mAllocator = nullptr;
			mVk.vkDestroyDevice(mDevice, nullptr);
			advanceGeneration();
		}
		if (VK_NULL_HANDLE != mSurface)
			mVk.vkDestroySurfaceKHR(mInstance, mSurface, nullptr);
		if (VK_NULL_HANDLE != mInstance)
			mVk.vkDestroyInstance(mInstance, nullptr);
		mDescriptorPool = VK_NULL_HANDLE;
		mPresentPipeline = VK_NULL_HANDLE;
		mPresentLayout = VK_NULL_HANDLE;
		mPresentSetLayout = VK_NULL_HANDLE;
		mNearest = mLinear = VK_NULL_HANDLE;
		mPresentPass = VK_NULL_HANDLE;
		mCommandPool = VK_NULL_HANDLE;
		mDevice = VK_NULL_HANDLE;
		mSurface = VK_NULL_HANDLE;
		mInstance = VK_NULL_HANDLE;
		mPhysicalDevice = VK_NULL_HANDLE;
		mSwapchainFormat = VK_FORMAT_UNDEFINED;
		mRecording = false;
		mImageIndex = -1;
		mInPresentPass = false;
		mPresentSubmitted = false;
		mOverlayOn = false;
		mGameTexture = nullptr;
		mGameView = VK_NULL_HANDLE;
		mWindow = nullptr;
	}

	bool VulkanBackend::createBuffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage)
	{
		VkBufferCreateInfo info { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		info.size = size;
		info.usage = usage;
		info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		// Host-visible, coherent (no flushes) and mapped for its life; read back ones (transfer destinations) cached
		VmaAllocationCreateInfo allocation {};
		allocation.usage = VMA_MEMORY_USAGE_AUTO;
		allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | ((usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT)
			? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
		allocation.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		VmaAllocationInfo allocated {};
		if (vmaCreateBuffer(mAllocator, &info, &allocation, &buffer.mBuffer, &buffer.mAllocation, &allocated) != VK_SUCCESS)
		{
			buffer = Buffer();
			return false;
		}
		buffer.mMapped = static_cast<uint8*>(allocated.pMappedData);
		buffer.mSize = size;
		return true;
	}

	void VulkanBackend::destroyBuffer(Buffer& buffer)
	{
		if (VK_NULL_HANDLE != buffer.mBuffer)
			vmaDestroyBuffer(mAllocator, buffer.mBuffer, buffer.mAllocation);
		buffer = Buffer();
	}

	bool VulkanBackend::createTexture(Texture& texture, int width, int height, VkFormat format, Kind kind)
	{
		VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		info.imageType = VK_IMAGE_TYPE_2D;
		info.format = format;
		info.extent = { uint32(width), uint32(height), 1 };
		info.mipLevels = 1;
		info.arrayLayers = 1;
		info.samples = VK_SAMPLE_COUNT_1_BIT;
		info.tiling = VK_IMAGE_TILING_OPTIMAL;
		info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
			| ((kind == Kind::Output) ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
		info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		VmaAllocationCreateInfo allocation {};
		allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
		if (vmaCreateImage(mAllocator, &info, &allocation, &texture.mImage, &texture.mAllocation, nullptr) != VK_SUCCESS)
		{
			texture = Texture();
			return false;
		}
		VkImageViewCreateInfo viewInfo { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		viewInfo.image = texture.mImage;
		viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		viewInfo.format = format;
		// The game's image: 0x00RRGGBB as B8G8R8A8 with alpha at one
		viewInfo.components.a = (kind == Kind::Image) ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_IDENTITY;
		viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		if (mVk.vkCreateImageView(mDevice, &viewInfo, nullptr, &texture.mView) != VK_SUCCESS)
		{
			destroyTexture(texture);
			return false;
		}
		texture.mFormat = format;
		texture.mWidth = width;
		texture.mHeight = height;
		texture.mLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		return true;
	}

	void VulkanBackend::destroyTexture(Texture& texture)
	{
		if (VK_NULL_HANDLE != texture.mView)
			mVk.vkDestroyImageView(mDevice, texture.mView, nullptr);
		if (VK_NULL_HANDLE != texture.mImage)
			vmaDestroyImage(mAllocator, texture.mImage, texture.mAllocation);
		texture = Texture();
	}

	VkCommandBuffer VulkanBackend::beginRecording()
	{
		Slot& slot = mSlots[size_t(mSlot)];
		if (!mRecording)
		{
			if (!mDeferredTextures.empty())
			{
				mVk.vkDeviceWaitIdle(mDevice);
				for (const uint64 id : mDeferredIds)
					ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(id));
				for (Texture& texture : mDeferredTextures)
					destroyTexture(texture);
				mDeferredTextures.clear();
				mDeferredIds.clear();
			}
			waitSlot(slot);
			const uint32 firstQuery = uint32(mSlot) * 2;
			if (mTimed[size_t(mSlot)])
			{
				uint64 ticks[2] = {};
				if (mVk.vkGetQueryPoolResults(mDevice, mQueryPool, firstQuery, 2, sizeof(ticks), ticks, sizeof(uint64), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS
					&& ticks[1] >= ticks[0])
					mGpuMs = double(ticks[1] - ticks[0]) * mTimestampPeriod / 1e6;
				mTimed[size_t(mSlot)] = false;
			}
			mVk.vkResetCommandBuffer(slot.mCommands, 0);
			VkCommandBufferBeginInfo info { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			mVk.vkBeginCommandBuffer(slot.mCommands, &info);
			if (VK_NULL_HANDLE != mQueryPool)
			{
				mVk.vkCmdResetQueryPool(slot.mCommands, mQueryPool, firstQuery, 2);
				mVk.vkCmdWriteTimestamp(slot.mCommands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, mQueryPool, firstQuery);
			}
			slot.mStagingUsed = 0;
			mRecording = true;
		}
		return slot.mCommands;
	}

	VkCommandBuffer VulkanBackend::transferCommands()
	{
		const VkCommandBuffer commands = beginRecording();
		if (!mInPresentPass)
			return commands;
		Slot& slot = mSlots[size_t(mSlot)];
		if (!mUploadRecording)
		{
			mVk.vkResetCommandBuffer(slot.mUploads, 0);
			VkCommandBufferBeginInfo info { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			mVk.vkBeginCommandBuffer(slot.mUploads, &info);
			mUploadRecording = true;
		}
		return slot.mUploads;
	}

	void VulkanBackend::submitSlot(bool present)
	{
		Slot& slot = mSlots[size_t(mSlot)];
		VkCommandBuffer buffers[2];
		uint32 count = 0;
		if (mUploadRecording)
		{
			mVk.vkEndCommandBuffer(slot.mUploads);
			buffers[count++] = slot.mUploads;
		}
		mVk.vkEndCommandBuffer(slot.mCommands);
		buffers[count++] = slot.mCommands;
		const bool withImage = present && mImageIndex >= 0;
		// The slot's done-signal: the timeline's next value, else its fence (reset first)
		VkFence fence = slot.mFence;
		if (VK_NULL_HANDLE != mTimeline)
		{
			slot.mTimelineValue = ++mTimelineNext;
			fence = VK_NULL_HANDLE;
		}
		else
			mVk.vkResetFences(mDevice, 1, &slot.mFence);
		if (mCaps.mEnhancedBarriers && nullptr != mVk.vkQueueSubmit2)
		{
			// synchronization2's submission: the semaphores with their stages and (the timeline's) value
			VkCommandBufferSubmitInfo commandInfos[2] = { { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO }, { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO } };
			for (uint32 i = 0; i < count; ++i)
				commandInfos[i].commandBuffer = buffers[i];
			VkSemaphoreSubmitInfo wait { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
			wait.semaphore = slot.mImageAvailable;
			wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			VkSemaphoreSubmitInfo signals[2] = { { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO }, { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO } };
			uint32 signalCount = 0;
			if (withImage)
			{
				signals[signalCount].semaphore = mRenderFinished[size_t(mImageIndex)];
				signals[signalCount++].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
			}
			if (VK_NULL_HANDLE != mTimeline)
			{
				signals[signalCount].semaphore = mTimeline;
				signals[signalCount].value = slot.mTimelineValue;
				signals[signalCount++].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
			}
			VkSubmitInfo2 info { VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
			info.waitSemaphoreInfoCount = withImage ? 1 : 0;
			info.pWaitSemaphoreInfos = &wait;
			info.commandBufferInfoCount = count;
			info.pCommandBufferInfos = commandInfos;
			info.signalSemaphoreInfoCount = signalCount;
			info.pSignalSemaphoreInfos = signals;
			mVk.vkQueueSubmit2(mQueue, 1, &info, fence);
		}
		else
		{
			const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
			VkSemaphore signals[2] = {};
			uint64 signalValues[2] = {};			// (a binary semaphore's is ignored)
			uint32 signalCount = 0;
			if (withImage)
				signals[signalCount++] = mRenderFinished[size_t(mImageIndex)];
			if (VK_NULL_HANDLE != mTimeline)
			{
				signalValues[signalCount] = slot.mTimelineValue;
				signals[signalCount++] = mTimeline;
			}
			VkTimelineSemaphoreSubmitInfo timelineInfo { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
			timelineInfo.signalSemaphoreValueCount = signalCount;
			timelineInfo.pSignalSemaphoreValues = signalValues;
			VkSubmitInfo info { VK_STRUCTURE_TYPE_SUBMIT_INFO };
			info.pNext = (VK_NULL_HANDLE != mTimeline) ? &timelineInfo : nullptr;
			if (withImage)
			{
				info.waitSemaphoreCount = 1;
				info.pWaitSemaphores = &slot.mImageAvailable;
				info.pWaitDstStageMask = &waitStage;
			}
			info.signalSemaphoreCount = signalCount;
			info.pSignalSemaphores = signals;
			info.commandBufferCount = count;
			info.pCommandBuffers = buffers;
			mVk.vkQueueSubmit(mQueue, 1, &info, fence);
		}
		mRecording = false;
		mUploadRecording = false;
	}

	void VulkanBackend::waitSlot(const Slot& slot)
	{
		if (VK_NULL_HANDLE == mTimeline)
		{
			mVk.vkWaitForFences(mDevice, 1, &slot.mFence, VK_TRUE, UINT64_MAX);
			return;
		}
		if (slot.mTimelineValue == 0)
			return;					// (nothing submitted from it yet)
		VkSemaphoreWaitInfo info { VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
		info.semaphoreCount = 1;
		info.pSemaphores = &mTimeline;
		info.pValues = &slot.mTimelineValue;
		mVk.vkWaitSemaphores(mDevice, &info, UINT64_MAX);
	}

	void VulkanBackend::submitAndWait()
	{
		if (!mRecording)
			return;
		submitSlot(false);
		Slot& slot = mSlots[size_t(mSlot)];
		waitSlot(slot);
	}

	VkDeviceSize VulkanBackend::stage(const void* data, VkDeviceSize size)
	{
		beginRecording();
		Slot* slot = &mSlots[size_t(mSlot)];
		const VkDeviceSize aligned = (slot->mStagingUsed + 15) & ~VkDeviceSize(15);
		if (aligned + size > slot->mStaging.mSize)
		{
			if (mInPresentPass)
				return UINT64_MAX;		// the recording can't be submitted inside the pass: this upload waits for the next
			// Full: the recording so far done, then a larger buffer if one upload needs it
			submitAndWait();
			if (size > slot->mStaging.mSize)
			{
				destroyBuffer(slot->mStaging);
				createBuffer(slot->mStaging, std::max(size, slot->mStaging.mSize * 2), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
			}
			beginRecording();
			slot = &mSlots[size_t(mSlot)];
		}
		const VkDeviceSize offset = (slot->mStagingUsed + 15) & ~VkDeviceSize(15);
		std::memcpy(slot->mStaging.mMapped + offset, data, size_t(size));
		slot->mStagingUsed = offset + size;
		return offset;
	}

	void VulkanBackend::barrier(VkCommandBuffer commands, Texture& texture, VkImageLayout layout)
	{
		VkImageMemoryBarrier2 info { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
		info.oldLayout = texture.mLayout;
		info.newLayout = layout;
		info.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.image = texture.mImage;
		info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		// Coarse but simple: everything before (reads by shaders and copies, writes by copies and passes) against the next use
		info.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		info.srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		info.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
		info.dstAccessMask = (layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) ? VK_ACCESS_2_TRANSFER_WRITE_BIT
			: (layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) ? VK_ACCESS_2_TRANSFER_READ_BIT : VK_ACCESS_2_SHADER_READ_BIT;
		pipelineBarrier(commands, &info, 1);
		texture.mLayout = layout;
	}

	void VulkanBackend::pipelineBarrier(VkCommandBuffer commands, const VkImageMemoryBarrier2* barriers, uint32 count)
	{
		if (mCaps.mEnhancedBarriers && nullptr != mVk.vkCmdPipelineBarrier2)
		{
			VkDependencyInfo dependency { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			dependency.imageMemoryBarrierCount = count;
			dependency.pImageMemoryBarriers = barriers;
			mVk.vkCmdPipelineBarrier2(commands, &dependency);
			return;
		}
		// The floor: one legacy barrier with the stages' union (the classic bits are the same values in both forms)
		VkPipelineStageFlags source = 0, destination = 0;
		std::vector<VkImageMemoryBarrier> legacy(count, VkImageMemoryBarrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER });
		for (uint32 i = 0; i < count; ++i)
		{
			const VkImageMemoryBarrier2& b = barriers[i];
			source |= VkPipelineStageFlags(b.srcStageMask);
			destination |= VkPipelineStageFlags(b.dstStageMask);
			legacy[i].srcAccessMask = VkAccessFlags(b.srcAccessMask);
			legacy[i].dstAccessMask = VkAccessFlags(b.dstAccessMask);
			legacy[i].oldLayout = b.oldLayout;
			legacy[i].newLayout = b.newLayout;
			legacy[i].srcQueueFamilyIndex = b.srcQueueFamilyIndex;
			legacy[i].dstQueueFamilyIndex = b.dstQueueFamilyIndex;
			legacy[i].image = b.image;
			legacy[i].subresourceRange = b.subresourceRange;
		}
		mVk.vkCmdPipelineBarrier(commands, (source != 0) ? source : VkPipelineStageFlags(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT),
			(destination != 0) ? destination : VkPipelineStageFlags(VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT), 0, 0, nullptr, 0, nullptr, count, legacy.data());
	}

	void VulkanBackend::beginMarker(const char* name)
	{
		if (!mDebugUtils || VK_NULL_HANDLE == mDevice)
			return;
		VkDebugUtilsLabelEXT label { VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT };
		label.pLabelName = name;
		mVk.vkCmdBeginDebugUtilsLabelEXT(beginRecording(), &label);
	}

	void VulkanBackend::endMarker()
	{
		if (mDebugUtils && mRecording)
			mVk.vkCmdEndDebugUtilsLabelEXT(mSlots[size_t(mSlot)].mCommands);
	}

	bool VulkanBackend::copyToTexture(Texture& texture, const void* pixels, VkDeviceSize size)
	{
		const VkDeviceSize offset = stage(pixels, size);
		if (offset == UINT64_MAX)
			return false;
		const VkCommandBuffer commands = transferCommands();
		barrier(commands, texture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
		VkBufferImageCopy region {};
		region.bufferOffset = offset;
		region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		region.imageExtent = { uint32(texture.mWidth), uint32(texture.mHeight), 1 };
		mVk.vkCmdCopyBufferToImage(commands, mSlots[size_t(mSlot)].mStaging.mBuffer, texture.mImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
		barrier(commands, texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		return true;
	}

	bool VulkanBackend::ensureTexture(Texture& texture, int width, int height, VkFormat format, Kind kind, bool exact)
	{
		const bool fits = VK_NULL_HANDLE != texture.mImage && texture.mFormat == format
			&& (exact ? (texture.mWidth == width && texture.mHeight == height) : (texture.mWidth >= width && texture.mHeight >= height));
		if (fits)
			return false;
		// In use by the recording or by frames in flight: done first
		submitAndWait();
		mVk.vkDeviceWaitIdle(mDevice);
		const int newWidth = exact ? width : std::max(width, texture.mWidth);
		const int newHeight = exact ? height : std::max(height, texture.mHeight);
		destroyTexture(texture);
		if (!createTexture(texture, std::max(newWidth, 1), std::max(newHeight, 1), format, kind))
			HANAHANU_LOG_ERROR("vulkan backend: can't create a {}x{} image", newWidth, newHeight);
		return true;
	}

	void VulkanBackend::updateDescriptors()
	{
		// Every image the sets name must be in its read layout first (a new image: a recording made it so, or the dummy)
		std::vector<VkDescriptorImageInfo> images;
		std::vector<VkWriteDescriptorSet> writes;
		images.reserve(16);
		const auto add = [&](VkDescriptorSet set, uint32 binding, const Texture& texture, VkSampler sampler)
		{
			const Texture& used = (VK_NULL_HANDLE != texture.mView && texture.mLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) ? texture : mDummy;
			images.push_back({ sampler, used.mView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL });
			VkWriteDescriptorSet write { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
			write.dstSet = set;
			write.dstBinding = binding;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes.push_back(write);
		};
		for (int source = 0; source < 2; ++source)
			for (int filter = 0; filter < 2; ++filter)
			{
				const Texture& image = (source == 1 && nullptr != mGameTexture) ? *mGameTexture : (source == 1) ? mDummy : mImage;
				add(mPresentSets[source][filter], 0, image, (filter == 1) ? mLinear : mNearest);
				add(mPresentSets[source][filter], 1, mOverlay, (filter == 1) ? mLinear : mNearest);
			}
		mGameView = (nullptr != mGameTexture) ? mGameTexture->mView : VK_NULL_HANDLE;
		for (size_t i = 0; i < writes.size(); ++i)
			writes[i].pImageInfo = &images[i];
		mVk.vkUpdateDescriptorSets(mDevice, uint32(writes.size()), writes.data(), 0, nullptr);
	}

	bool VulkanBackend::setVSync(bool enabled)
	{
		mVSync = enabled;
		mSwapchainDirty = true;
		return true;
	}

	void VulkanBackend::getOutputSize(int& width, int& height) const
	{
		width = 0;
		height = 0;
		if (nullptr != mWindow)
			SDL_GetWindowSizeInPixels(mWindow, &width, &height);
	}

	void VulkanBackend::upload(const Framebuffer& image)
	{
		if (VK_NULL_HANDLE == mDevice || image.getWidth() <= 0 || image.getHeight() <= 0 || mInPresentPass || nullptr != mGameTexture)
			return;				// (an extension's texture is the image instead)
		bool remade = ensureTexture(mImage, image.getWidth(), image.getHeight(), VK_FORMAT_B8G8R8A8_UNORM, Kind::Image, true);
		copyToTexture(mImage, image.getPixels(), VkDeviceSize(image.getWidth()) * image.getHeight() * 4);
		if (remade)
		{
			submitAndWait();
			updateDescriptors();
		}
	}

	void VulkanBackend::setGameTexture(const Texture* texture)
	{
		mGameTexture = texture;
		const VkImageView view = (nullptr != texture) ? texture->mView : VK_NULL_HANDLE;
		if (VK_NULL_HANDLE != mDevice && view != mGameView)
		{
			submitAndWait();
			updateDescriptors();
		}
	}

	void VulkanBackend::uploadOverlay(const Framebuffer* overlay)
	{
		mOverlayOn = false;
		if (VK_NULL_HANDLE == mDevice || nullptr == overlay || overlay->getWidth() <= 0 || overlay->getHeight() <= 0 || mInPresentPass)
			return;
		bool remade = ensureTexture(mOverlay, overlay->getWidth(), overlay->getHeight(), VK_FORMAT_B8G8R8A8_UNORM, Kind::ImageWithAlpha, true);
		copyToTexture(mOverlay, overlay->getPixels(), VkDeviceSize(overlay->getWidth()) * overlay->getHeight() * 4);
		if (remade)
		{
			submitAndWait();
			updateDescriptors();
		}
		mOverlayOn = true;
	}

	void VulkanBackend::drawGame(const Presentation& presentation)
	{
		if (VK_NULL_HANDLE == mDevice)
			return;
		const VkCommandBuffer commands = beginRecording();

		// The swapchain at the window's size and the V-Sync setting
		int width = 0;
		int height = 0;
		getOutputSize(width, height);
		if (mSwapchainDirty || uint32(width) != mOutput.width || uint32(height) != mOutput.height)
		{
			if (width <= 0 || height <= 0)
				return;
			mVk.vkDeviceWaitIdle(mDevice);
			std::string error;
			if (!createSwapchain(&error))
				HANAHANU_LOG_ERROR("vulkan backend: {}", error);
			if (VK_NULL_HANDLE == mSwapchain)
				return;
		}

		Slot& slot = mSlots[size_t(mSlot)];
		uint32 index = 0;
		VkResult result = mVk.vkAcquireNextImageKHR(mDevice, mSwapchain, UINT64_MAX, slot.mImageAvailable, VK_NULL_HANDLE, &index);
		if (result == VK_ERROR_OUT_OF_DATE_KHR)
		{
			mSwapchainDirty = true;
			return;						// this pass shows nothing; the next one makes the swapchain again
		}
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
		{
			HANAHANU_LOG_ERROR("vulkan backend: {}", fail("vkAcquireNextImageKHR", result));
			return;
		}
		if (result == VK_SUBOPTIMAL_KHR)
			mSwapchainDirty = true;
		mImageIndex = int(index);

		const VkClearValue clear {};
		if (VK_NULL_HANDLE == mPresentPass)
		{
			// Dynamic rendering: the image into the attachment layout here, into the present layout at the end (endPresentPass)
			presentBarrier(commands, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
			VkRenderingAttachmentInfo color { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
			color.imageView = mSwapchainViews[index];
			color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			color.clearValue = clear;
			VkRenderingInfo rendering { VK_STRUCTURE_TYPE_RENDERING_INFO };
			rendering.renderArea = { { 0, 0 }, mExtent };
			rendering.layerCount = 1;
			rendering.colorAttachmentCount = 1;
			rendering.pColorAttachments = &color;
			mVk.vkCmdBeginRendering(commands, &rendering);
		}
		else
		{
			VkRenderPassBeginInfo passInfo { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			passInfo.renderPass = mPresentPass;
			passInfo.framebuffer = mSwapchainFramebuffers[index];
			passInfo.renderArea = { { 0, 0 }, mExtent };
			passInfo.clearValueCount = 1;
			passInfo.pClearValues = &clear;
			mVk.vkCmdBeginRenderPass(commands, &passInfo, VK_SUBPASS_CONTENTS_INLINE);
		}
		mInPresentPass = true;

		const Texture& source = (nullptr != mGameTexture) ? *mGameTexture : mImage;
		if (VK_NULL_HANDLE != source.mImage && source.mLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
		{
			const Rect rect = rotateRect(computeGameRect(int(mOutput.width), int(mOutput.height), source.mWidth, source.mHeight, presentation), mRotation,
				float(mOutput.width), float(mOutput.height));
			const VkViewport viewport { rect.mX, rect.mY, rect.mWidth, rect.mHeight, 0.0f, 1.0f };
			VkRect2D scissor { { int32(std::max(rect.mX, 0.0f)), int32(std::max(rect.mY, 0.0f)) }, { uint32(rect.mWidth), uint32(rect.mHeight) } };
			scissor.extent.width = std::min(scissor.extent.width, mExtent.width - uint32(scissor.offset.x));
			scissor.extent.height = std::min(scissor.extent.height, mExtent.height - uint32(scissor.offset.y));
			mVk.vkCmdSetViewport(commands, 0, 1, &viewport);
			mVk.vkCmdSetScissor(commands, 0, 1, &scissor);
			const bool overlay = mOverlayOn;		// (sampled by uv: also over a larger image)
			const VkDescriptorSet set = mPresentSets[(nullptr != mGameTexture) ? 1 : 0][(presentation.mFilter == FilterMode::Nearest) ? 0 : 1];
			PresentParameters parameters { { float(source.mWidth), float(source.mHeight) }, (presentation.mFilter == FilterMode::PixelArt) ? 1 : 0, overlay ? 1 : 0,
				int32(presentation.mShader), mRotation, {} };
			mVk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, mPresentPipeline);
			mVk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, mPresentLayout, 0, 1, &set, 0, nullptr);
			mVk.vkCmdPushConstants(commands, mPresentLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(parameters), &parameters);
			mVk.vkCmdDraw(commands, 4, 1, 0, 0);
		}
		const VkViewport full { 0.0f, 0.0f, float(mExtent.width), float(mExtent.height), 0.0f, 1.0f };
		const VkRect2D fullScissor { { 0, 0 }, mExtent };
		mVk.vkCmdSetViewport(commands, 0, 1, &full);
		mVk.vkCmdSetScissor(commands, 0, 1, &fullScissor);
	}

	bool VulkanBackend::readOutput(Framebuffer& image)
	{
		if (!mInPresentPass || mImageIndex < 0 || !mSwapchainReadable)
			return false;
		const VkDeviceSize size = VkDeviceSize(mExtent.width) * mExtent.height * 4;
		Slot& slot = mSlots[size_t(mSlot)];
		const VkCommandBuffer commands = slot.mCommands;
		endPresentPass(commands);
		if (mReadback.mSize < size)
		{
			// (the buffer isn't used by this recording)
			destroyBuffer(mReadback);
			createBuffer(mReadback, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		}
		Texture swapchainImage;
		swapchainImage.mImage = mSwapchainImages[size_t(mImageIndex)];
		swapchainImage.mLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
		barrier(commands, swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
		VkBufferImageCopy region {};
		region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		region.imageExtent = { mExtent.width, mExtent.height, 1 };
		mVk.vkCmdCopyImageToBuffer(commands, swapchainImage.mImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mReadback.mBuffer, 1, &region);
		barrier(commands, swapchainImage, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

		// Submitted now (waiting for the image, signalling the present), present() then only presents
		writeEndTimestamp(commands);
		submitSlot(true);
		waitSlot(slot);
		mPresentSubmitted = true;

		// The window's way round (pre-rotation turned it)
		const bool bgra = (mSwapchainFormat == VK_FORMAT_B8G8R8A8_UNORM);
		const uint32 width = mOutput.width;
		const uint32 height = mOutput.height;
		image.resize(int(width), int(height));
		for (uint32 y = 0; y < height; ++y)
		{
			uint32* out = image.getRow(int(y));
			for (uint32 x = 0; x < width; ++x)
			{
				uint32 sx = x;
				uint32 sy = y;
				switch (mRotation)
				{
					case 1:		sx = height - 1 - y;	sy = x;					break;
					case 2:		sx = width - 1 - x;		sy = height - 1 - y;	break;
					case 3:		sx = y;					sy = width - 1 - x;		break;
					default:	break;
				}
				const uint8* p = mReadback.mMapped + (size_t(sy) * mExtent.width + sx) * 4;
				out[x] = bgra ? ((uint32(p[2]) << 16) | (uint32(p[1]) << 8) | p[0]) : ((uint32(p[0]) << 16) | (uint32(p[1]) << 8) | p[2]);
			}
		}
		return true;
	}

	void VulkanBackend::presentBarrier(VkCommandBuffer commands, VkImageLayout from, VkImageLayout to)
	{
		// The acquired image: its acquire semaphore waits at the attachment output stage, the present needs no stage
		VkImageMemoryBarrier2 info { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
		info.oldLayout = from;
		info.newLayout = to;
		info.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.image = mSwapchainImages[size_t(mImageIndex)];
		info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		info.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		if (to == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
		{
			info.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
			info.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		}
		else
			info.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		pipelineBarrier(commands, &info, 1);
	}

	void VulkanBackend::endPresentPass(VkCommandBuffer commands)
	{
		if (VK_NULL_HANDLE == mPresentPass)
		{
			mVk.vkCmdEndRendering(commands);
			presentBarrier(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		}
		else
			mVk.vkCmdEndRenderPass(commands);		// (its final layout the present's)
		mInPresentPass = false;
	}

	void VulkanBackend::writeEndTimestamp(VkCommandBuffer commands)
	{
		if (VK_NULL_HANDLE == mQueryPool)
			return;
		mVk.vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, mQueryPool, uint32(mSlot) * 2 + 1);
		mTimed[size_t(mSlot)] = true;
	}

	void VulkanBackend::present()
	{
		if (VK_NULL_HANDLE == mDevice)
			return;
		if (!mPresentSubmitted)
		{
			const VkCommandBuffer commands = beginRecording();
			if (mInPresentPass)
				endPresentPass(commands);
			writeEndTimestamp(commands);
			submitSlot(true);
		}
		if (mImageIndex >= 0)
		{
			const uint32 index = uint32(mImageIndex);
			VkPresentInfoKHR info { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
			info.waitSemaphoreCount = 1;
			info.pWaitSemaphores = &mRenderFinished[index];
			info.swapchainCount = 1;
			info.pSwapchains = &mSwapchain;
			info.pImageIndices = &index;
			const VkResult result = mVk.vkQueuePresentKHR(mQueue, &info);
			if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
				mSwapchainDirty = true;
		}
		mInPresentPass = false;
		mPresentSubmitted = false;
		mImageIndex = -1;
		mSlot = (mSlot + 1) % SLOT_COUNT;
		vmaSetCurrentFrameIndex(mAllocator, ++mPresented);		// (VMA's budget fetched again)
		checkBudget();
	}

	bool VulkanBackend::startImGui()
	{
		if (VK_NULL_HANDLE == mDevice || !ImGui_ImplSDL3_InitForVulkan(mWindow))
			return false;
		const auto loader = [](const char* name, void* user) -> PFN_vkVoidFunction
		{
			const VulkanBackend* self = static_cast<const VulkanBackend*>(user);
			return self->mVk.vkGetInstanceProcAddr(self->mInstance, name);
		};
		ImGui_ImplVulkan_InitInfo info {};
		info.ApiVersion = VK_API_VERSION_1_1;
		info.Instance = mInstance;
		info.PhysicalDevice = mPhysicalDevice;
		info.Device = mDevice;
		info.QueueFamily = mQueueFamily;
		info.Queue = mQueue;
		info.DescriptorPoolSize = 256;
		info.MinImageCount = std::max<uint32>(mMinImageCount, 2);
		info.ImageCount = std::max<uint32>(uint32(mSwapchainImages.size()), info.MinImageCount);
		info.PipelineInfoMain.RenderPass = mPresentPass;
		info.PipelineInfoMain.Subpass = 0;
		info.UseDynamicRendering = (VK_NULL_HANDLE == mPresentPass);
		info.PipelineInfoMain.PipelineRenderingCreateInfo = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
		info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
		info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &mSwapchainFormat;
		info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
		info.CheckVkResultFn = &imguiCheck;
		if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_1, loader, this) || !ImGui_ImplVulkan_Init(&info))
		{
			ImGui_ImplSDL3_Shutdown();
			return false;
		}
		mImGui = true;
		return true;
	}

	void VulkanBackend::stopImGui()
	{
		if (!mImGui)
			return;
		mVk.vkDeviceWaitIdle(mDevice);
		for (auto& [id, texture] : mDevTextures)
		{
			ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(id));
			destroyTexture(texture);
		}
		mDevTextures.clear();
		ImGui_ImplVulkan_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		mImGui = false;
	}

	void VulkanBackend::newImGuiFrame()
	{
		ImGui_ImplVulkan_NewFrame();
		ImGui_ImplSDL3_NewFrame();
	}

	void VulkanBackend::renderImGui()
	{
		if (!mInPresentPass)
			return;
		ImDrawData* data = ImGui::GetDrawData();
		if (0 != mRotation && nullptr != data)
		{
			// Pre-rotation: the draw lists turned as the game's image (the backend's projection has no rotation)
			const ImVec2 origin = data->DisplayPos;
			const ImVec2 size = data->DisplaySize;
			const auto turn = [&](ImVec2 point)
			{
				const Rect rect = rotateRect({ point.x - origin.x, point.y - origin.y, 0.0f, 0.0f }, mRotation, size.x, size.y);
				return ImVec2(rect.mX, rect.mY);
			};
			for (ImDrawList* list : data->CmdLists)
			{
				for (ImDrawVert& vertex : list->VtxBuffer)
					vertex.pos = turn(vertex.pos);
				for (ImDrawCmd& command : list->CmdBuffer)
				{
					const ImVec2 a = turn({ command.ClipRect.x, command.ClipRect.y });
					const ImVec2 b = turn({ command.ClipRect.z, command.ClipRect.w });
					command.ClipRect = { std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y) };
				}
			}
			data->DisplayPos = { 0.0f, 0.0f };
			if (mRotation & 1)
			{
				data->DisplaySize = { size.y, size.x };
				data->FramebufferScale = { data->FramebufferScale.y, data->FramebufferScale.x };
			}
		}
		ImGui_ImplVulkan_RenderDrawData(data, mSlots[size_t(mSlot)].mCommands);
	}

	uint64 VulkanBackend::createTexture(int width, int height)
	{
		if (!mImGui || width <= 0 || height <= 0)
			return 0;
		Texture texture;
		if (!createTexture(texture, width, height, VK_FORMAT_B8G8R8A8_UNORM, Kind::Image))
			return 0;
		// Read layout before ImGui names it (the first update fills it)
		barrier(transferCommands(), texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		const VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(texture.mView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		const uint64 id = reinterpret_cast<uint64>(set);
		mDevTextures[id] = texture;
		return id;
	}

	bool VulkanBackend::updateTexture(uint64 id, const Framebuffer& image)
	{
		const auto found = mDevTextures.find(id);
		if (found == mDevTextures.end() || image.getWidth() != found->second.mWidth || image.getHeight() != found->second.mHeight)
			return false;
		copyToTexture(found->second, image.getPixels(), VkDeviceSize(image.getWidth()) * image.getHeight() * 4);
		return true;		// (a skipped upload shows the previous image this time)
	}

	void VulkanBackend::destroyTexture(uint64 id)
	{
		const auto found = mDevTextures.find(id);
		if (found == mDevTextures.end())
			return;
		// In use by recordings (also by this pass's dev UI): during the pass, removed at the next pass's start
		if (mInPresentPass)
		{
			mDeferredTextures.push_back(found->second);
			mDeferredIds.push_back(id);
			mDevTextures.erase(found);
			return;
		}
		submitAndWait();
		mVk.vkDeviceWaitIdle(mDevice);
		ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(id));
		destroyTexture(found->second);
		mDevTextures.erase(found);
	}

	bool VulkanBackend::getGpuMemory(uint64& usage, uint64& budget) const
	{
		if (nullptr == mAllocator)
			return false;
		const VkPhysicalDeviceMemoryProperties* properties = nullptr;
		vmaGetMemoryProperties(mAllocator, &properties);
		VmaBudget budgets[VK_MAX_MEMORY_HEAPS] = {};
		vmaGetHeapBudgets(mAllocator, budgets);
		usage = budget = 0;
		for (uint32 heap = 0; heap < properties->memoryHeapCount; ++heap)		// (the device-local heaps)
			if ((properties->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0)
			{
				usage += budgets[heap].usage;
				budget += budgets[heap].budget;
			}
		return true;
	}

}
