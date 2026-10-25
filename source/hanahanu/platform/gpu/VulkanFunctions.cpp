/*
*	The Vulkan functions (see VulkanFunctions.h).
*/

#include "hanahanu/platform/gpu/VulkanFunctions.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>


namespace hanahanu::platform::gpu
{

	bool VulkanFunctions::loadGlobal(std::string* outError)
	{
		vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
		if (nullptr == vkGetInstanceProcAddr)
		{
			if (nullptr != outError)
				*outError = std::string("no Vulkan loader: ") + SDL_GetError();
			return false;
		}
		#define HANAHANU_VK_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(VK_NULL_HANDLE, #name));
		HANAHANU_VK_GLOBAL_FUNCTIONS(HANAHANU_VK_LOAD)
		#undef HANAHANU_VK_LOAD
		if (nullptr == vkCreateInstance)
		{
			if (nullptr != outError)
				*outError = "missing vkCreateInstance";
			return false;
		}
		return true;
	}

	bool VulkanFunctions::loadInstance(VkInstance instance, std::string* outError)
	{
		bool ok = true;
		#define HANAHANU_VK_LOAD(name) \
			name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name)); \
			if (nullptr == name && ok) \
			{ \
				ok = false; \
				if (nullptr != outError) \
					*outError = "missing " #name; \
			}
		HANAHANU_VK_INSTANCE_FUNCTIONS(HANAHANU_VK_LOAD)
		#undef HANAHANU_VK_LOAD
		#define HANAHANU_VK_LOAD_OPTIONAL(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name));
		HANAHANU_VK_OPTIONAL_INSTANCE_FUNCTIONS(HANAHANU_VK_LOAD_OPTIONAL)
		#undef HANAHANU_VK_LOAD_OPTIONAL
		return ok;
	}

	bool VulkanFunctions::loadDevice(VkDevice device, std::string* outError)
	{
		bool ok = true;
		#define HANAHANU_VK_LOAD(name) \
			name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); \
			if (nullptr == name && ok) \
			{ \
				ok = false; \
				if (nullptr != outError) \
					*outError = "missing " #name; \
			}
		HANAHANU_VK_DEVICE_FUNCTIONS(HANAHANU_VK_LOAD)
		#undef HANAHANU_VK_LOAD
		return ok;
	}

	void VulkanFunctions::loadOptionalDevice(VkDevice device, bool core13, bool core12)
	{
		#define HANAHANU_VK_LOAD(name, alias) \
			name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, core13 ? #name : #alias));
		HANAHANU_VK_OPTIONAL_DEVICE_FUNCTIONS(HANAHANU_VK_LOAD)
		#undef HANAHANU_VK_LOAD
		#define HANAHANU_VK_LOAD(name, alias) \
			name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, core12 ? #name : #alias));
		HANAHANU_VK_OPTIONAL_DEVICE_FUNCTIONS_12(HANAHANU_VK_LOAD)
		#undef HANAHANU_VK_LOAD
	}

}
