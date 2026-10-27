/*
*	The "vulkan" backend (floor Vulkan 1.1, written against 1.3): the same design as the opengl backend. The game's image presented by the present
*	pass (shaders/vulkan_present.frag: scaling, aspect, the filters, the overlay) into the swapchain image, the dev UI
*	over it (ImGui's Vulkan backend). The API loaded at run time (VulkanFunctions.h); the SPIR-V committed
*	(shaders/spirv/, cmake/HanahanuVulkan.cmake). An engine's extension draws with the device through the "For an
*	engine's extension" part (its image presented instead of the uploaded one: setGameTexture).
*
*	Frames: two in flight, each with its command buffer (begun at the first upload or draw of a pass, submitted by
*	present()), its staging buffer and its fence; uploads during the present pass (the dev panels' images, made while
*	the dev UI is built) go to the slot's upload command buffer, submitted just before it. Images the GPU reads are re-made (after waiting for the device) only
*	when they must grow or change size.
*
*	Capabilities (docs/GRAPHICS_BACKENDS.md 6): the version used is the lower of the instance's (1.3) and the device's;
*	features queried with vkGetPhysicalDeviceFeatures2 and enabled only where used (dynamic rendering: core on 1.3,
*	VK_KHR_dynamic_rendering on 1.2; the present pass and ImGui on it, a render pass at the floor; an extension's drawing). Memory through VulkanMemoryAllocator (getAllocator).
*	The frames' sync: one timeline semaphore (1.2 core), each slot waiting for the value its last submission signals;
*	the floor's a fence per slot. Barriers through pipelineBarrier: synchronization2 (1.3 core, VK_KHR_synchronization2
*	on 1.2; submitted with vkQueueSubmit2 too) where the device has it, else the legacy calls. Markers: VK_EXT_debug_utils'
*	labels where the instance has it.
*/

#pragma once

#include "hanahanu/platform/gpu/GpuBackend.h"
#include "hanahanu/platform/gpu/VulkanFunctions.h"

#include "vk_mem_alloc.h"

#include <array>
#include <unordered_map>
#include <vector>


namespace hanahanu::platform::gpu
{

	class VulkanBackend : public GpuBackend
	{
	public:
		~VulkanBackend() override		{ destroy(); }

		BackendType getType() const override		{ return BackendType::Vulkan; }
		std::string getDescription() const override		{ return mDescription; }

		bool create(SDL_Window* window, bool vsync) override;
		void destroy() override;
		bool setVSync(bool enabled) override;
		void getOutputSize(int& width, int& height) const override;

		void upload(const Framebuffer& image) override;
		void drawGame(const Presentation& presentation) override;
		void present() override;
		bool readOutput(Framebuffer& image) override;

		void uploadOverlay(const Framebuffer* overlay) override;
		double getGpuMs() const override				{ return mGpuMs; }
		bool getGpuMemory(uint64& usage, uint64& budget) const override;
		void beginMarker(const char* name) override;	// (begins the pass's recording, as beginRecording)
		void endMarker() override;

		bool startImGui() override;
		void stopImGui() override;
		void newImGuiFrame() override;
		void renderImGui() override;

		uint64 createTexture(int width, int height) override;
		bool updateTexture(uint64 texture, const Framebuffer& image) override;
		void destroyTexture(uint64 texture) override;

	public:
		// For an engine's extension (its own drawing on this device, e.g. Hanuka's frame renderer): its images, buffers,
		// pipelines and passes made with these, recorded into the pass's command buffer before drawGame; outside the
		// present pass (isInPresentPass). An extension's image presented as the game's image: setGameTexture.
		struct Texture
		{
			VkImage mImage = VK_NULL_HANDLE;
			VmaAllocation mAllocation = nullptr;
			VkImageView mView = VK_NULL_HANDLE;
			VkFormat mFormat = VK_FORMAT_UNDEFINED;
			int mWidth = 0;
			int mHeight = 0;
			VkImageLayout mLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		};

		struct Buffer
		{
			VkBuffer mBuffer = VK_NULL_HANDLE;
			VmaAllocation mAllocation = nullptr;
			uint8* mMapped = nullptr;
			VkDeviceSize mSize = 0;
		};

		// Texture uses: what the image is made for (format, alpha; Output: a colour attachment too)
		enum class Kind : uint8 { Image, ImageWithAlpha, Data, Output };

		VulkanFunctions& getVk()						{ return mVk; }
		VkDevice getDevice() const						{ return mDevice; }
		VkPhysicalDevice getPhysicalDevice() const		{ return mPhysicalDevice; }
		// The samplers' anisotropy at most: samplerAnisotropy (1.0 core) enabled where the device has it, else 1
		float getMaxAnisotropy() const					{ return mMaxAnisotropy; }
		// An extension's own images and buffers: vmaCreateImage / vmaCreateBuffer on it
		VmaAllocator getAllocator() const				{ return mAllocator; }
		VkSampler getNearestSampler() const				{ return mNearest; }
		bool isInPresentPass() const					{ return mInPresentPass; }
		VkShaderModule createShaderModule(const uint32_t* code, size_t size);
		// A triangle strip over the viewport (4 vertices, the quad vertex shader: uv 0..1), no blending; viewport and
		// scissor dynamic. A null `pass`: for dynamic rendering into `format` (BackendCaps::mDynamicRendering)
		bool createQuadPipeline(VkShaderModule fragment, VkPipelineLayout layout, VkRenderPass pass, VkPipeline& pipeline, VkFormat format = VK_FORMAT_UNDEFINED);
		bool createTexture(Texture& texture, int width, int height, VkFormat format, Kind kind);
		void destroyTexture(Texture& texture);
		// Makes `texture` at least / exactly that size (after waiting for the device); true if it was re-made
		bool ensureTexture(Texture& texture, int width, int height, VkFormat format, Kind kind, bool exact);
		bool copyToTexture(Texture& texture, const void* pixels, VkDeviceSize size);
		bool createBuffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage);
		void destroyBuffer(Buffer& buffer);
		VkCommandBuffer beginRecording();							// the pass's command buffer
		void submitAndWait();										// the recording so far, done (no swapchain image)
		void barrier(VkCommandBuffer commands, Texture& texture, VkImageLayout layout);
		// Image barriers in synchronization2's form: vkCmdPipelineBarrier2 where the device has it (BackendCaps::
		// mEnhancedBarriers), else one vkCmdPipelineBarrier with the masks' classic bits (the same values; none: top /
		// bottom of the pipe)
		void pipelineBarrier(VkCommandBuffer commands, const VkImageMemoryBarrier2* barriers, uint32 count);
		// `texture` (in its read layout) presented instead of the uploaded image, uploads ignored meanwhile; null: the
		// uploaded image again. Called after each drawing: a new image view is named in the present sets then (after
		// waiting for the device). The extension keeps the texture alive until it calls setGameTexture(nullptr).
		void setGameTexture(const Texture* texture);

	private:
		struct Slot
		{
			VkCommandBuffer mCommands = VK_NULL_HANDLE;
			VkCommandBuffer mUploads = VK_NULL_HANDLE;		// uploads recorded while the present pass is open
			VkSemaphore mImageAvailable = VK_NULL_HANDLE;
			VkFence mFence = VK_NULL_HANDLE;				// (the floor's: no timeline semaphore)
			uint64 mTimelineValue = 0;						// what its last submission signals on mTimeline; 0: none yet
			Buffer mStaging;
			VkDeviceSize mStagingUsed = 0;
		};

	private:
		bool createDevice(std::string* outError);
		bool createSwapchain(std::string* outError);
		void destroySwapchain();
		bool createPipelines(std::string* outError);

		// The pass's recording
		VkCommandBuffer transferCommands();							// the recording, or its uploads during the present pass
		// The slot's recording (its uploads first) submitted: with the acquired image's semaphores when `present`
		void submitSlot(bool present);
		void waitSlot(const Slot& slot);			// its last submission done (the timeline's value or its fence)
		// Into this slot's staging buffer; UINT64_MAX if it's full during the present pass (the upload skipped)
		VkDeviceSize stage(const void* data, VkDeviceSize size);
		void updateDescriptors();
		// The present pass: a render pass at the floor, dynamic rendering (with the swapchain image's barriers) above it
		void presentBarrier(VkCommandBuffer commands, VkImageLayout from, VkImageLayout to);
		void endPresentPass(VkCommandBuffer commands);

	private:
		VulkanFunctions mVk;
		SDL_Window* mWindow = nullptr;
		std::string mDescription;
		bool mVSync = true;

		VkInstance mInstance = VK_NULL_HANDLE;
		VkSurfaceKHR mSurface = VK_NULL_HANDLE;
		VkPhysicalDevice mPhysicalDevice = VK_NULL_HANDLE;
		VkDevice mDevice = VK_NULL_HANDLE;
		VmaAllocator mAllocator = nullptr;
		uint32 mQueueFamily = 0;
		VkQueue mQueue = VK_NULL_HANDLE;
		VkCommandPool mCommandPool = VK_NULL_HANDLE;

		// Swapchain
		VkSwapchainKHR mSwapchain = VK_NULL_HANDLE;
		VkFormat mSwapchainFormat = VK_FORMAT_UNDEFINED;
		VkExtent2D mExtent = {};					// the swapchain's (the panel's way round when pre-rotated)
		VkExtent2D mOutput = {};					// the window's: what's drawn, before the rotation
		int mRotation = 0;							// pre-rotation, quarter turns clockwise (Android's currentTransform)
		bool mSwapchainReadable = false;			// TRANSFER_SRC (readOutput)
		bool mSwapchainDirty = false;
		std::vector<VkImage> mSwapchainImages;
		std::vector<VkImageView> mSwapchainViews;
		std::vector<VkFramebuffer> mSwapchainFramebuffers;
		std::vector<VkSemaphore> mRenderFinished;	// per swapchain image
		uint32 mMinImageCount = 2;

		// Frames in flight
		static constexpr int SLOT_COUNT = 2;
		std::array<Slot, SLOT_COUNT> mSlots;
		VkSemaphore mTimeline = VK_NULL_HANDLE;		// BackendCaps::mTimelineSync's
		uint64 mTimelineNext = 0;					// the last value signalled
		bool mDebugUtils = false;					// the instance has VK_EXT_debug_utils (the markers)
		bool mMemoryBudget = false;					// VK_EXT_memory_budget enabled (VMA's budget the OS's, else its estimate)
		float mMaxAnisotropy = 1.0f;
		int mSlot = 0;
		uint32 mPresented = 0;
		bool mRecording = false;
		bool mUploadRecording = false;
		std::vector<Texture> mDeferredTextures;		// dev textures removed during a present pass
		std::vector<uint64> mDeferredIds;
		int mImageIndex = -1;						// the acquired swapchain image
		bool mInPresentPass = false;
		bool mPresentSubmitted = false;				// readOutput submitted the pass already

		// Passes and pipelines
		VkRenderPass mPresentPass = VK_NULL_HANDLE;
		VkSampler mNearest = VK_NULL_HANDLE;
		VkSampler mLinear = VK_NULL_HANDLE;
		VkDescriptorSetLayout mPresentSetLayout = VK_NULL_HANDLE;
		VkPipelineLayout mPresentLayout = VK_NULL_HANDLE;
		VkPipeline mPresentPipeline = VK_NULL_HANDLE;
		VkDescriptorPool mDescriptorPool = VK_NULL_HANDLE;
		VkDescriptorSet mPresentSets[2][2] = {};		// [extension's texture (1) or image (0)][linear (1) or nearest (0)]

		// Images
		Texture mImage;								// the game's image
		Texture mOverlay;
		Texture mDummy;								// 1x1, where an image is missing
		const Texture* mGameTexture = nullptr;		// setGameTexture's (not owned)
		VkImageView mGameView = VK_NULL_HANDLE;		// the one named in the present sets
		bool mOverlayOn = false;
		Buffer mReadback;


		// Dev textures (ImGui descriptor set -> image)
		std::unordered_map<uint64, Texture> mDevTextures;
		bool mImGui = false;

		// GPU time: two timestamps per slot (its recording's start and end), read after its fence
		VkQueryPool mQueryPool = VK_NULL_HANDLE;
		double mTimestampPeriod = 0.0;				// nanoseconds per tick
		std::array<bool, SLOT_COUNT> mTimed = {};
		double mGpuMs = -1.0;
		void writeEndTimestamp(VkCommandBuffer commands);
	};

}
