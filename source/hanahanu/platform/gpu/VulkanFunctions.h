/*
*	The Vulkan functions the vulkan backend uses, loaded at run time (no loader library linked; VK_NO_PROTOTYPES): the
*	global ones through SDL_Vulkan_GetVkGetInstanceProcAddr, then the instance's and the device's. The declarations are
*	the Khronos Vulkan-Headers' (cmake/HanahanuVulkan.cmake).
*/

#pragma once

#include <vulkan/vulkan.h>

#include <string>


namespace hanahanu::platform::gpu
{

	#define HANAHANU_VK_GLOBAL_FUNCTIONS(X) \
		X(vkCreateInstance) \
		X(vkEnumerateInstanceVersion)

	#define HANAHANU_VK_INSTANCE_FUNCTIONS(X) \
		X(vkDestroyInstance) \
		X(vkEnumeratePhysicalDevices) \
		X(vkGetPhysicalDeviceProperties) \
		X(vkGetPhysicalDeviceFeatures2) \
		X(vkGetPhysicalDeviceQueueFamilyProperties) \
		X(vkGetPhysicalDeviceMemoryProperties) \
		X(vkGetPhysicalDeviceFormatProperties) \
		X(vkEnumerateDeviceExtensionProperties) \
		X(vkGetPhysicalDeviceSurfaceSupportKHR) \
		X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
		X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
		X(vkGetPhysicalDeviceSurfacePresentModesKHR) \
		X(vkDestroySurfaceKHR) \
		X(vkCreateDevice) \
		X(vkGetDeviceProcAddr)

	#define HANAHANU_VK_DEVICE_FUNCTIONS(X) \
		X(vkDestroyDevice) \
		X(vkGetDeviceQueue) \
		X(vkDeviceWaitIdle) \
		X(vkCreateSwapchainKHR) \
		X(vkDestroySwapchainKHR) \
		X(vkGetSwapchainImagesKHR) \
		X(vkAcquireNextImageKHR) \
		X(vkQueuePresentKHR) \
		X(vkQueueSubmit) \
		X(vkCreateImage) \
		X(vkDestroyImage) \
		X(vkCreateImageView) \
		X(vkDestroyImageView) \
		X(vkGetImageMemoryRequirements) \
		X(vkBindImageMemory) \
		X(vkCreateBuffer) \
		X(vkDestroyBuffer) \
		X(vkGetBufferMemoryRequirements) \
		X(vkBindBufferMemory) \
		X(vkAllocateMemory) \
		X(vkFreeMemory) \
		X(vkMapMemory) \
		X(vkUnmapMemory) \
		X(vkCreateSampler) \
		X(vkDestroySampler) \
		X(vkCreateRenderPass) \
		X(vkDestroyRenderPass) \
		X(vkCreateFramebuffer) \
		X(vkDestroyFramebuffer) \
		X(vkCreateShaderModule) \
		X(vkDestroyShaderModule) \
		X(vkCreatePipelineLayout) \
		X(vkDestroyPipelineLayout) \
		X(vkCreateGraphicsPipelines) \
		X(vkDestroyPipeline) \
		X(vkCreatePipelineCache) \
		X(vkGetPipelineCacheData) \
		X(vkDestroyPipelineCache) \
		X(vkCreateDescriptorSetLayout) \
		X(vkDestroyDescriptorSetLayout) \
		X(vkCreateDescriptorPool) \
		X(vkDestroyDescriptorPool) \
		X(vkAllocateDescriptorSets) \
		X(vkResetDescriptorPool) \
		X(vkUpdateDescriptorSets) \
		X(vkCreateCommandPool) \
		X(vkDestroyCommandPool) \
		X(vkAllocateCommandBuffers) \
		X(vkBeginCommandBuffer) \
		X(vkEndCommandBuffer) \
		X(vkResetCommandBuffer) \
		X(vkCreateFence) \
		X(vkDestroyFence) \
		X(vkWaitForFences) \
		X(vkResetFences) \
		X(vkCreateSemaphore) \
		X(vkDestroySemaphore) \
		X(vkCmdBeginRenderPass) \
		X(vkCmdEndRenderPass) \
		X(vkCmdBindPipeline) \
		X(vkCmdBindDescriptorSets) \
		X(vkCmdPushConstants) \
		X(vkCmdSetViewport) \
		X(vkCmdSetScissor) \
		X(vkCmdDraw) \
		X(vkCmdDrawIndexed) \
		X(vkCmdBindVertexBuffers) \
		X(vkCmdBindIndexBuffer) \
		X(vkCmdSetDepthBias) \
		X(vkCmdClearAttachments) \
		X(vkCmdPipelineBarrier) \
		X(vkCmdCopyBufferToImage) \
		X(vkCmdCopyImageToBuffer) \
		X(vkCreateQueryPool) \
		X(vkDestroyQueryPool) \
		X(vkCmdResetQueryPool) \
		X(vkCmdWriteTimestamp) \
		X(vkGetQueryPoolResults)

	// Optional device functions (BackendCaps says which are there): the core name where the device's version has it,
	// else the extension's alias; null when neither is enabled
	#define HANAHANU_VK_OPTIONAL_DEVICE_FUNCTIONS(X) \
		X(vkCmdBeginRendering, vkCmdBeginRenderingKHR) \
		X(vkCmdEndRendering, vkCmdEndRenderingKHR)

	struct VulkanFunctions
	{
		PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
		#define HANAHANU_VK_MEMBER(name) PFN_##name name = nullptr;
		HANAHANU_VK_GLOBAL_FUNCTIONS(HANAHANU_VK_MEMBER)
		HANAHANU_VK_INSTANCE_FUNCTIONS(HANAHANU_VK_MEMBER)
		HANAHANU_VK_DEVICE_FUNCTIONS(HANAHANU_VK_MEMBER)
		#define HANAHANU_VK_OPTIONAL_MEMBER(name, alias) PFN_##name name = nullptr;
		HANAHANU_VK_OPTIONAL_DEVICE_FUNCTIONS(HANAHANU_VK_OPTIONAL_MEMBER)
		#undef HANAHANU_VK_OPTIONAL_MEMBER
		#undef HANAHANU_VK_MEMBER

		// Each false with the first missing function's name (vkEnumerateInstanceVersion may be missing: Vulkan 1.0)
		bool loadGlobal(std::string* outError);
		bool loadInstance(VkInstance instance, std::string* outError);
		bool loadDevice(VkDevice device, std::string* outError);
		// The optional ones (after loadDevice), by their core names when `core` (the device's version has them)
		void loadOptionalDevice(VkDevice device, bool core);
	};

}
