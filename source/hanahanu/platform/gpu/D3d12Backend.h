/*
*	The "d3d12" backend (Direct3D 12; Windows 10 and later), following docs/GRAPHICS_BACKENDS.md 5: feature level 11_0 and
*	Shader Model 6.0 the floor (its shaders DXIL 6.0, compiled at build time), the device's level, shader model, root
*	signature version, binding tier and barriers queried into BackendCaps (logged); the Agility SDK's runtime where the
*	executable ships it, else the inbox one. Memory through D3D12MA (docs/GRAPHICS_BACKENDS.md 2.4, 5.4: placed resources
*	in its heaps, committed ones where it judges better). The same design as the vulkan backend. A flip-model swap chain on the window's HWND
*	(tearing without V-Sync where allowed, a frame-latency waitable object); the game's image uploaded to a texture (B8G8R8A8, alpha forced
*	to one by the view) and drawn with the presentation shader (D3dCommon.h, shaders/present_rules.hlsl; its constants as
*	root constants, its two textures as a descriptor table, its samplers static), the overlay over it; the dev UI through
*	ImGui's DX12 backend, its textures' descriptors from the backend's shader-visible heap.
*
*	Frames: two in flight, each with its command allocator, its upload buffer (a linear allocator, grown when a frame
*	needs more) and its fence value. One command list, opened at a pass's first upload or draw (getCommandList) and
*	submitted by present(); objects the GPU may still read (a re-made texture, a destroyed dev texture) are released
*	once their frame is done (releaseLater).
*
*	An engine's extension records into getCommandList() before drawGame and presents its own texture instead of the
*	uploaded image (setGameTexture; in the pixel shader resource state when drawGame runs).
*/

#pragma once

#include "hanahanu/platform/gpu/GpuBackend.h"

#include <D3D12MemAlloc.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <unordered_map>
#include <vector>


namespace hanahanu::platform::gpu
{

	class D3d12Backend : public GpuBackend
	{
	public:
		~D3d12Backend() override		{ destroy(); }

		BackendType getType() const override		{ return BackendType::Direct3D12; }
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
		double getCpuWaitMs() const override			{ return mCpuWaitMs; }
		bool getGpuMemory(uint64& usage, uint64& budget) const override;

		bool startImGui() override;
		void stopImGui() override;
		void newImGuiFrame() override;
		void renderImGui() override;

		uint64 createTexture(int width, int height) override;
		bool updateTexture(uint64 texture, const Framebuffer& image) override;
		void destroyTexture(uint64 texture) override;

	public:
		static constexpr int FRAME_COUNT = 2;

		// For an engine's extension
		ID3D12Device* getDevice() const					{ return mDevice.Get(); }
		// A buffer or texture in a heap of that type, through D3D12MA (the allocation owns the resource: release it, or
		// releaseLater it, instead of the resource)
		HRESULT createResource(D3D12_HEAP_TYPE heap, const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state,
			const D3D12_CLEAR_VALUE* clear, Microsoft::WRL::ComPtr<D3D12MA::Allocation>& allocation);
		ID3D12CommandQueue* getQueue() const			{ return mQueue.Get(); }
		ID3D12GraphicsCommandList* getCommandList();	// open until present(); null if the backend isn't running
		void beginMarker(const char* name) override;	// (opens the command list as getCommandList)
		void endMarker() override;
		void setGameTexture(ID3D12Resource* texture, int width, int height);	// null: the uploaded image again
		void releaseLater(Microsoft::WRL::ComPtr<IUnknown> object);		// after the current frame is done on the GPU
		// A whole texture's move between two of the states the backends use (PRESENT / COMMON, RENDER_TARGET, COPY_DEST,
		// COPY_SOURCE, PIXEL_SHADER_RESOURCE, DEPTH_WRITE), recorded into the command list: an enhanced barrier where the
		// device has them (BackendCaps::mEnhancedBarriers: the layout, sync and access of each state), else (the floor) a
		// legacy transition
		void transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
		void waitForGpu();
		// The frame being recorded: its slot (0 … FRAME_COUNT − 1) and the presents so far. When the number changes, the
		// slot's previous frame is done on the GPU: what the extension keeps per slot is free again
		int getFrameSlot() const						{ return mFrame; }
		uint64 getFrameNumber() const					{ return mPresented; }

	private:
		struct Texture
		{
			Microsoft::WRL::ComPtr<D3D12MA::Allocation> mAllocation;
			D3D12_RESOURCE_STATES mState = D3D12_RESOURCE_STATE_COMMON;
			int mWidth = 0;
			int mHeight = 0;

			ID3D12Resource* resource() const	{ return (nullptr != mAllocation) ? mAllocation->GetResource() : nullptr; }
		};
		struct Frame
		{
			Microsoft::WRL::ComPtr<ID3D12CommandAllocator> mAllocator;
			Microsoft::WRL::ComPtr<D3D12MA::Allocation> mUpload;
			uint8* mUploadMapped = nullptr;
			uint64 mUploadSize = 0;
			uint64 mUploadUsed = 0;
			uint64 mFenceValue = 0;				// signalled when the GPU finished this frame
			bool mTimed = false;				// its timestamps resolved
			std::vector<Microsoft::WRL::ComPtr<IUnknown>> mRetired;
			std::vector<uint32> mRetiredDescriptors;
		};

		void waitForFence(uint64 value);		// timed (getCpuWaitMs)
		bool beginRecording();
		void submit();							// closes and executes the list (recording stops)
		void finishFrame(Frame& frame);			// after its fence: retired objects freed, its GPU time read
		bool updateTargets();					// the swap chain's buffers at the window's size
		bool makeTexture(Texture& texture, int width, int height);
		void copyToTexture(Texture& texture, const Framebuffer& image);
		void transition(Texture& texture, D3D12_RESOURCE_STATES state);
		uint32 allocateDescriptor();			// in the shader-visible heap; UINT32_MAX if full
		D3D12_CPU_DESCRIPTOR_HANDLE cpuDescriptor(uint32 index) const;
		D3D12_GPU_DESCRIPTOR_HANDLE gpuDescriptor(uint32 index) const;
		void createView(ID3D12Resource* resource, D3D12_CPU_DESCRIPTOR_HANDLE where, bool alpha);	// B8G8R8A8 without alpha: forced to one
		void logDeviceRemoved();				// the reason and, with DRED on, its breadcrumbs and page fault (once)

	private:
		SDL_Window* mWindow = nullptr;
		bool mVSync = true;
		std::string mDescription;
		Microsoft::WRL::ComPtr<IDXGIFactory4> mFactory;
		UINT mSwapFlags = 0;					// the swap chain's (ResizeBuffers takes them again)
		void* mFrameLatency = nullptr;			// HANDLE: the swap chain's frame-latency waitable object
		Microsoft::WRL::ComPtr<ID3D12Device> mDevice;
		Microsoft::WRL::ComPtr<D3D12MA::Allocator> mAllocator;		// (released after every allocation, the extension's too)
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> mInfoQueue;		// the debug layer's messages (HANAHANU_D3D_DEBUG)
		Microsoft::WRL::ComPtr<ID3D12CommandQueue> mQueue;
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> mList;
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> mList7;	// the same, for enhanced barriers (where used)
		Microsoft::WRL::ComPtr<ID3D12Fence> mFence;
		void* mFenceEvent = nullptr;			// HANDLE
		uint64 mFenceValue = 0;
		std::array<Frame, FRAME_COUNT> mFrames;
		int mFrame = 0;
		uint64 mPresented = 0;
		bool mRecording = false;
		bool mDeviceRemoved = false;			// (logged)

		static constexpr UINT BUFFER_COUNT = 2;
		Microsoft::WRL::ComPtr<IDXGISwapChain3> mSwapChain;
		std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, BUFFER_COUNT> mBuffers;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> mTargetHeap;
		UINT mTargetSize = 0;					// the RTV descriptors' increment
		int mTargetWidth = 0;
		int mTargetHeight = 0;
		int mBuffer = -1;						// the buffer drawGame made a render target (until present), else -1

		Microsoft::WRL::ComPtr<ID3D12RootSignature> mRootSignature;
		Microsoft::WRL::ComPtr<ID3D12PipelineState> mPipeline;

		// Views: the originals in a CPU heap (0 image, 1 overlay, 2 the extension's texture, 3 none), copied per frame
		// into the shader-visible heap's pair 2 × frame; the rest of that heap for ImGui and the dev textures
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> mViewHeap;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> mShaderHeap;
		UINT mViewSize = 0;
		static constexpr uint32 SHADER_DESCRIPTORS = 256;
		std::vector<uint32> mFreeDescriptors;

		Texture mImage;
		Texture mOverlay;
		bool mOverlayOn = false;
		Microsoft::WRL::ComPtr<ID3D12Resource> mGameTexture;
		int mGameWidth = 0;
		int mGameHeight = 0;
		bool mImGui = false;

		struct DevTexture
		{
			Texture mTexture;
			uint32 mDescriptor = 0;
		};
		std::unordered_map<uint64, DevTexture> mDevTextures;		// by ImGui's id (the GPU descriptor)

		// GPU time: two timestamps per frame, resolved into a readback buffer, read when the frame is done
		Microsoft::WRL::ComPtr<ID3D12QueryHeap> mQueries;
		Microsoft::WRL::ComPtr<D3D12MA::Allocation> mQueryReadback;
		uint64 mTimestampFrequency = 0;
		double mGpuMs = -1.0;
		double mWaitMs = 0.0;					// this present's waits so far
		double mCpuWaitMs = -1.0;
	};

}
