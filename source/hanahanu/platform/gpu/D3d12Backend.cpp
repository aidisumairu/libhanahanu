/*
*	The "d3d12" backend (see D3d12Backend.h).
*/

#include "hanahanu/platform/gpu/D3d12Backend.h"
#include "hanahanu/platform/gpu/D3dCommon.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_sdl3.h>

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <d3d12sdklayers.h>
#include <format>


namespace
{
	#include "hanahanu/platform/gpu/d3d_present_vs_dxil.h"
	#include "hanahanu/platform/gpu/d3d_present_ps_dxil.h"
	#include "hanahanu/platform/gpu/d3d_present_ps_dxil66.h"		// (Shader Model 6.6, BINDLESS)
}


namespace hanahanu::platform::gpu
{

	using Microsoft::WRL::ComPtr;

	namespace
	{
		constexpr DXGI_FORMAT FORMAT = DXGI_FORMAT_B8G8R8A8_UNORM;
		constexpr uint32 VIEW_IMAGE = 0, VIEW_OVERLAY = 1, VIEW_GAME = 2, VIEW_NONE = 3, VIEW_COUNT = 4;
		constexpr uint32 PRESENT_DESCRIPTORS = 2 * D3d12Backend::FRAME_COUNT;		// the per-frame pairs

		D3D12_RESOURCE_DESC bufferDesc(uint64 size)
		{
			D3D12_RESOURCE_DESC desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Width = size;
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
			return desc;
		}
	}

	bool D3d12Backend::create(SDL_Window* window, bool vsync)
	{
		mWindow = window;
		mVSync = vsync;
		const HWND hwnd = static_cast<HWND>(getWindowHwnd(window));
		const auto fail = [this](const std::string& what, HRESULT result)
		{
			HANAHANU_LOG_WARNING("d3d12 backend: {} (0x{:08x})", what, uint32(result));
			destroy();
			return false;
		};
		if (nullptr == hwnd)
			return fail("the window has no HWND", E_FAIL);

		// The debug layer in Debug builds (docs/GRAPHICS_BACKENDS.md 2.5), when Windows' Graphics Tools are installed
		// GPU-based validation with it when HANAHANU_D3D12_GBV is set (slow: GRAPHICS_BACKENDS.md 2.5 has it as a separate
		// run); DRED's breadcrumbs and page faults with it too (5.4: logged if the device is removed; no Graphics Tools needed)
		HRESULT result = S_OK;
		mDeviceRemoved = false;
		if (wantDebugLayer())
		{
			ComPtr<ID3D12Debug> debug;
			if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
			{
				debug->EnableDebugLayer();
				ComPtr<ID3D12Debug1> debug1;
				if (isEnvSet("HANAHANU_D3D12_GBV") && SUCCEEDED(debug.As(&debug1)))
				{
					debug1->SetEnableGPUBasedValidation(TRUE);
					HANAHANU_LOG_INFO("d3d12 backend: GPU-based validation on (HANAHANU_D3D12_GBV)");
				}
			}
			else
				HANAHANU_LOG_WARNING("d3d12 backend: no debug layer (Windows' Graphics Tools aren't installed)");
			ComPtr<ID3D12DeviceRemovedExtendedDataSettings> dred;
			if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dred))))
			{
				dred->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
				dred->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
			}
		}

		// The factory and the adapter (the high-performance one where DXGI 1.6 can say); the device at the floor, feature
		// level 11_0 (docs/GRAPHICS_BACKENDS.md 1, 5.2)
		ComPtr<IDXGIFactory2> factory;
		std::string dxgi;
		if (!createFactory(factory, dxgi) || FAILED(result = factory.As(&mFactory)))
			return fail("no DXGI 1.4 factory", result);
		const ComPtr<IDXGIAdapter1> preferred = pickAdapter(factory.Get());
		if (FAILED(result = D3D12CreateDevice(preferred.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&mDevice))))
			return fail("can't create the device", result);
		if (SUCCEEDED(mDevice.As(&mInfoQueue)))		// (only with the debug layer)
		{
			// Not reported: clearing to a colour the render target wasn't made for (a performance hint; the engines clear
			// to colours of their own, e.g. a level's fog)
			D3D12_MESSAGE_ID hidden[] = { D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE };
			D3D12_INFO_QUEUE_FILTER filter = {};
			filter.DenyList.NumIDs = UINT(std::size(hidden));
			filter.DenyList.pIDList = hidden;
			mInfoQueue->AddStorageFilterEntries(&filter);
			HANAHANU_LOG_INFO("d3d12 backend: the debug layer is on, its messages logged at each present");
		}
		ComPtr<IDXGIAdapter1> adapter;
		mFactory->EnumAdapterByLuid(mDevice->GetAdapterLuid(), IID_PPV_ARGS(&adapter));
		// The memory allocator (docs/GRAPHICS_BACKENDS.md 2.4): one thread records, and every texel is written before it's read
		D3D12MA::ALLOCATOR_DESC allocator = {};
		allocator.Flags = D3D12MA::ALLOCATOR_FLAG_SINGLETHREADED | D3D12MA::ALLOCATOR_FLAG_DEFAULT_POOLS_NOT_ZEROED;
		allocator.pDevice = mDevice.Get();
		allocator.pAdapter = adapter.Get();
		if (FAILED(result = D3D12MA::CreateAllocator(&allocator, &mAllocator)))
			return fail("can't create the memory allocator", result);

		// The capabilities (docs/GRAPHICS_BACKENDS.md 2.1, 5.2, 5.3): the highest device interface, the feature level, the
		// shader model (asked for the newest the headers know; the runtime lowers it), the root signature version, the
		// binding tier, enhanced barriers. The code's paths today are the floor's (legacy barriers, descriptor tables): the
		// tier says what the device could take
		ComPtr<ID3D12Device1> device1;
		ComPtr<ID3D12Device5> device5;
		ComPtr<ID3D12Device10> device10;
		const int interfaceVersion = SUCCEEDED(mDevice.As(&device10)) ? 10 : SUCCEEDED(mDevice.As(&device5)) ? 5
			: SUCCEEDED(mDevice.As(&device1)) ? 1 : 0;
		static constexpr D3D_FEATURE_LEVEL LEVELS[] = { D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
			D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
		D3D12_FEATURE_DATA_FEATURE_LEVELS levels = { UINT(std::size(LEVELS)), LEVELS, D3D_FEATURE_LEVEL_11_0 };
		mDevice->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
		D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = { D3D_HIGHEST_SHADER_MODEL };
		if (FAILED(mDevice->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))))
			shaderModel.HighestShaderModel = D3D_SHADER_MODEL_6_0;
		D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
		mDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options));
		D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12 = {};
		const bool enhancedBarriers = SUCCEEDED(mDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12)))
			&& options12.EnhancedBarriersSupported;
		BackendCaps caps;
		caps.mComputeShaders = true;
		caps.mTimelineSync = true;										// (ID3D12Fence)
		caps.mPersistentMapping = true;									// (upload heaps stay mapped)
		caps.mRootSignature11 = supportsRootSignature11(mDevice.Get());
		caps.mResourceBindingTier = uint32(options.ResourceBindingTier);
		caps.mBindless = shaderModel.HighestShaderModel >= D3D_SHADER_MODEL_6_6 && options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3;
		caps.mEnhancedBarriers = enhancedBarriers;
		caps.mTearing = supportsTearing(factory.Get());
		caps.mShaderModel = uint32(shaderModel.HighestShaderModel);
		caps.mTier = (caps.mBindless && caps.mEnhancedBarriers && levels.MaxSupportedFeatureLevel >= D3D_FEATURE_LEVEL_12_2) ? Tier::Modern
			: (caps.mRootSignature11 && options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_2) ? Tier::Mid : Tier::Floor;
		const D3D_FEATURE_LEVEL level = levels.MaxSupportedFeatureLevel;
		// The runtime: the Agility SDK's when D3D12Core.dll came from the executable's D3D12\ folder (cmake/HanahanuAgility.cmake),
		// else Windows' own (an OS too old for it, or an executable without its exports)
		std::string runtime = "inbox runtime";
		wchar_t core[MAX_PATH] = {}, exe[MAX_PATH] = {};
		if (const HMODULE module = GetModuleHandleW(L"D3D12Core.dll"); nullptr != module && GetModuleFileNameW(module, core, MAX_PATH) > 0
			&& GetModuleFileNameW(nullptr, exe, MAX_PATH) > 0)
		{
			std::wstring folder(exe);
			folder.resize(folder.find_last_of(L"\\/") + 1);
			if (std::wstring_view(core).starts_with(folder + L"D3D12\\"))
				runtime = std::format("Agility SDK {}", D3D12_SDK_VERSION);
		}
		caps.mApi = std::format("feature level {}_{}, ID3D12Device{}, {}, {}", (int(level) >> 12) & 0xf, (int(level) >> 8) & 0xf,
			(interfaceVersion > 0) ? std::to_string(interfaceVersion) : "", dxgi, runtime);
		BackendCaps floor;					// feature level 11_0, Shader Model 6.0, binding tier 1
		floor.mComputeShaders = true;
		floor.mTimelineSync = true;
		floor.mPersistentMapping = true;
		floor.mShaderModel = 0x60;
		floor.mResourceBindingTier = 1;
		setCaps(std::move(caps), std::move(floor));

		D3D12_COMMAND_QUEUE_DESC queue = {};
		queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		if (FAILED(result = mDevice->CreateCommandQueue(&queue, IID_PPV_ARGS(&mQueue))))
			return fail("can't create the command queue", result);
		for (Frame& frame : mFrames)
		{
			if (FAILED(result = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.mAllocator))))
				return fail("can't create a command allocator", result);
		}
		if (FAILED(result = mDevice->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, mFrames[0].mAllocator.Get(), nullptr, IID_PPV_ARGS(&mList))))
			return fail("can't create the command list", result);
		mList->Close();
		if (mCaps.mEnhancedBarriers && FAILED(mList.As(&mList7)))
			return fail("enhanced barriers without ID3D12GraphicsCommandList7", E_NOINTERFACE);
		if (FAILED(result = mDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mFence))))
			return fail("can't create the fence", result);
		mFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (nullptr == mFenceEvent)
			return fail("can't create the fence's event", HRESULT_FROM_WIN32(GetLastError()));

		// The swap chain: flip model (docs/GRAPHICS_BACKENDS.md 4.2); tearing allowed without V-Sync where supported; a
		// frame-latency waitable object (present() waits on it, timed)
		DXGI_SWAP_CHAIN_DESC1 desc = {};
		desc.Format = FORMAT;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = BUFFER_COUNT;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		mSwapFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (mCaps.mTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
		desc.Flags = mSwapFlags;
		ComPtr<IDXGISwapChain1> swapChain;
		if (FAILED(result = mFactory->CreateSwapChainForHwnd(mQueue.Get(), hwnd, &desc, nullptr, nullptr, &swapChain))
			|| FAILED(result = swapChain.As(&mSwapChain)))
			return fail("can't create the swap chain", result);
		mFactory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);		// (fullscreen is the window's, borderless)
		mFrameLatency = mSwapChain->GetFrameLatencyWaitableObject();

		D3D12_DESCRIPTOR_HEAP_DESC targets = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, BUFFER_COUNT, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
		D3D12_DESCRIPTOR_HEAP_DESC views = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, VIEW_COUNT, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
		D3D12_DESCRIPTOR_HEAP_DESC shader = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SHADER_DESCRIPTORS, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
		if (FAILED(result = mDevice->CreateDescriptorHeap(&targets, IID_PPV_ARGS(&mTargetHeap)))
			|| FAILED(result = mDevice->CreateDescriptorHeap(&views, IID_PPV_ARGS(&mViewHeap)))
			|| FAILED(result = mDevice->CreateDescriptorHeap(&shader, IID_PPV_ARGS(&mShaderHeap))))
			return fail("can't create the descriptor heaps", result);
		mTargetSize = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		mViewSize = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		for (uint32 i = SHADER_DESCRIPTORS; i-- > PRESENT_DESCRIPTORS;)
			mFreeDescriptors.push_back(i);
		D3D12_CPU_DESCRIPTOR_HANDLE none = mViewHeap->GetCPUDescriptorHandleForHeapStart();
		none.ptr += SIZE_T(VIEW_NONE) * mViewSize;
		createView(nullptr, none, false);

		// The presentation: root constants (b0), the two textures (t0, t1), static nearest and linear samplers (s0, s1); its
		// one pipeline made here, from the shaders compiled at build time (none is made while drawing). Bindless where the
		// caps have it (docs/GRAPHICS_BACKENDS.md 5.4): no table, the textures by their heap indices in the constants
		const auto started = std::chrono::steady_clock::now();
		D3D12_DESCRIPTOR_RANGE range = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0 };
		D3D12_ROOT_PARAMETER parameters[2] = {};
		parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[0].Constants = { 0, 0, sizeof(D3dPresentConstants) / 4 };
		parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
		parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		parameters[1].DescriptorTable = { 1, &range };
		parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
		D3D12_STATIC_SAMPLER_DESC samplers[2] = {};
		for (UINT i = 0; i < 2; ++i)
		{
			samplers[i].Filter = (i == 0) ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
			samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
			samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
			samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
			samplers[i].ShaderRegister = i;
			samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
		}
		const D3D12_ROOT_SIGNATURE_DESC signature = { mCaps.mBindless ? 1u : 2u, parameters, 2, samplers,
			mCaps.mBindless ? D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED : D3D12_ROOT_SIGNATURE_FLAG_NONE };
		if (FAILED(result = createRootSignature(mDevice.Get(), signature, mCaps.mRootSignature11, mRootSignature)))
			return fail("can't create the root signature", result);

		D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline = {};
		pipeline.pRootSignature = mRootSignature.Get();
		pipeline.VS = { D3D_PRESENT_VS_DXIL, sizeof(D3D_PRESENT_VS_DXIL) };		// (DXIL, Shader Model 6.0: the floor)
		pipeline.PS = mCaps.mBindless ? D3D12_SHADER_BYTECODE{ D3D_PRESENT_PS_DXIL66, sizeof(D3D_PRESENT_PS_DXIL66) }
			: D3D12_SHADER_BYTECODE{ D3D_PRESENT_PS_DXIL, sizeof(D3D_PRESENT_PS_DXIL) };
		pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		pipeline.SampleMask = UINT_MAX;
		pipeline.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		pipeline.RasterizerState.DepthClipEnable = TRUE;
		pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		pipeline.NumRenderTargets = 1;
		pipeline.RTVFormats[0] = FORMAT;
		pipeline.SampleDesc.Count = 1;
		if (FAILED(result = mDevice->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&mPipeline))))
			return fail("can't create the presentation's pipeline", result);
		setDebugName(mRootSignature.Get(), "present root signature");
		setDebugName(mPipeline.Get(), "present pipeline");
		HANAHANU_LOG_INFO("d3d12 backend: the presentation's root signature and pipeline made in {:.1f} ms",
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());

		// GPU time (not every queue has timestamps: then not measured)
		D3D12_QUERY_HEAP_DESC queries = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * FRAME_COUNT, 0 };
		if (FAILED(mQueue->GetTimestampFrequency(&mTimestampFrequency))
			|| FAILED(mDevice->CreateQueryHeap(&queries, IID_PPV_ARGS(&mQueries)))
			|| FAILED(createResource(D3D12_HEAP_TYPE_READBACK, bufferDesc(16 * FRAME_COUNT), D3D12_RESOURCE_STATE_COPY_DEST, nullptr, mQueryReadback)))
		{
			mQueries.Reset();
			mQueryReadback.Reset();
		}

		setDebugName(mQueue.Get(), "direct queue");
		setDebugName(mList.Get(), "frame command list");
		setDebugName(mShaderHeap.Get(), "shader-visible views");
		mDescription = std::format("Direct3D 12 ({})", getAdapterName(adapter.Get()));
		return updateTargets();
	}

	void D3d12Backend::destroy()
	{
		if (nullptr == mDevice)
			return;
		if (nullptr != mQueue && nullptr != mFence && nullptr != mFenceEvent)
			waitForGpu();
		mRecording = false;
		mBuffer = -1;
		if (mImGui)
			stopImGui();
		destroyExtension();
		for (Frame& frame : mFrames)
			frame = {};
		mFrame = 0;
		mPresented = 0;
		mDevTextures.clear();
		mFreeDescriptors.clear();
		mGameTexture.Reset();
		mGameWidth = mGameHeight = 0;
		mImage = {};
		mOverlay = {};
		mOverlayOn = false;
		mQueries.Reset();
		mQueryReadback.Reset();
		mTimestampFrequency = 0;
		mGpuMs = -1.0;
		mWaitMs = 0.0;
		mCpuWaitMs = -1.0;
		mPipeline.Reset();
		mRootSignature.Reset();
		mShaderHeap.Reset();
		mViewHeap.Reset();
		for (auto& buffer : mBuffers)
			buffer.Reset();
		mTargetHeap.Reset();
		mTargetWidth = mTargetHeight = 0;
		mSwapChain.Reset();
		if (nullptr != mFrameLatency)
			CloseHandle(mFrameLatency);
		mFrameLatency = nullptr;
		mSwapFlags = 0;
		mCaps = {};
		if (nullptr != mFenceEvent)
			CloseHandle(mFenceEvent);
		mFenceEvent = nullptr;
		mFence.Reset();
		mFenceValue = 0;
		mList7.Reset();
		mList.Reset();
		mQueue.Reset();
		mInfoQueue.Reset();
		mAllocator.Reset();
		mDevice.Reset();
		mFactory.Reset();
		mWindow = nullptr;
		advanceGeneration();
	}

	bool D3d12Backend::setVSync(bool enabled)
	{
		mVSync = enabled;		// (Present's interval)
		return true;
	}

	void D3d12Backend::getOutputSize(int& width, int& height) const
	{
		width = 0;
		height = 0;
		if (nullptr != mWindow)
			SDL_GetWindowSizeInPixels(mWindow, &width, &height);
	}

	void D3d12Backend::waitForGpu()
	{
		if (SUCCEEDED(mQueue->Signal(mFence.Get(), ++mFenceValue)))
			waitForFence(mFenceValue);
	}

	void D3d12Backend::waitForFence(uint64 value)
	{
		if (mFence->GetCompletedValue() >= value || FAILED(mFence->SetEventOnCompletion(value, mFenceEvent)))
			return;
		const auto start = std::chrono::steady_clock::now();
		WaitForSingleObject(mFenceEvent, INFINITE);
		mWaitMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	}

	bool D3d12Backend::beginRecording()
	{
		if (mRecording)
			return true;
		if (nullptr == mList)
			return false;
		Frame& frame = mFrames[size_t(mFrame)];
		if (FAILED(frame.mAllocator->Reset()) || FAILED(mList->Reset(frame.mAllocator.Get(), nullptr)))
			return false;
		mRecording = true;
		if (nullptr != mQueries)
			mList->EndQuery(mQueries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(mFrame) * 2);
		return true;
	}

	ID3D12GraphicsCommandList* D3d12Backend::getCommandList()
	{
		return beginRecording() ? mList.Get() : nullptr;
	}

	void D3d12Backend::beginMarker(const char* name)
	{
		// (metadata 0: a UTF-16 string, as PIX's own events and RenderDoc read them)
		if (!beginRecording())
			return;
		const std::wstring wide(name, name + std::strlen(name));		// (the names are ASCII)
		mList->BeginEvent(0, wide.c_str(), UINT((wide.size() + 1) * sizeof(wchar_t)));
	}

	void D3d12Backend::endMarker()
	{
		if (mRecording)
			mList->EndEvent();
	}

	void D3d12Backend::submit()
	{
		if (!mRecording)
			return;
		mList->Close();
		ID3D12CommandList* const lists[] = { mList.Get() };
		mQueue->ExecuteCommandLists(1, lists);
		mRecording = false;
	}

	void D3d12Backend::finishFrame(Frame& frame)
	{
		waitForFence(frame.mFenceValue);
		frame.mRetired.clear();
		mFreeDescriptors.insert(mFreeDescriptors.end(), frame.mRetiredDescriptors.begin(), frame.mRetiredDescriptors.end());
		frame.mRetiredDescriptors.clear();
		frame.mUploadUsed = 0;
		if (frame.mTimed && nullptr != mQueryReadback && mTimestampFrequency != 0)
		{
			const size_t index = size_t(&frame - mFrames.data());
			const D3D12_RANGE range = { index * 16, index * 16 + 16 };
			void* mapped = nullptr;
			if (SUCCEEDED(mQueryReadback->GetResource()->Map(0, &range, &mapped)))
			{
				uint64 times[2] = {};
				std::memcpy(times, static_cast<const uint8*>(mapped) + range.Begin, sizeof(times));
				const D3D12_RANGE written = { 0, 0 };
				mQueryReadback->GetResource()->Unmap(0, &written);
				if (times[1] >= times[0])
					mGpuMs = double(times[1] - times[0]) * 1000.0 / double(mTimestampFrequency);
			}
		}
		frame.mTimed = false;
	}

	namespace
	{
		// A legacy state as enhanced barriers' layout, sync and access (the Enhanced Barriers spec's mapping)
		struct BarrierScope
		{
			D3D12_BARRIER_LAYOUT mLayout;
			D3D12_BARRIER_SYNC mSync;
			D3D12_BARRIER_ACCESS mAccess;
		};

		BarrierScope barrierScope(D3D12_RESOURCE_STATES state)
		{
			switch (state)
			{
			case D3D12_RESOURCE_STATE_RENDER_TARGET:
				return { D3D12_BARRIER_LAYOUT_RENDER_TARGET, D3D12_BARRIER_SYNC_RENDER_TARGET, D3D12_BARRIER_ACCESS_RENDER_TARGET };
			case D3D12_RESOURCE_STATE_COPY_DEST:
				return { D3D12_BARRIER_LAYOUT_COPY_DEST, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST };
			case D3D12_RESOURCE_STATE_COPY_SOURCE:
				return { D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE };
			case D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:
				return { D3D12_BARRIER_LAYOUT_SHADER_RESOURCE, D3D12_BARRIER_SYNC_PIXEL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE };
			case D3D12_RESOURCE_STATE_DEPTH_WRITE:
				return { D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE, D3D12_BARRIER_SYNC_DEPTH_STENCIL, D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE };
			default:		// (PRESENT, COMMON: nothing reads or writes it in the list)
				return { D3D12_BARRIER_LAYOUT_COMMON, D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS };
			}
		}
	}

	HRESULT D3d12Backend::createResource(D3D12_HEAP_TYPE heap, const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state,
		const D3D12_CLEAR_VALUE* clear, ComPtr<D3D12MA::Allocation>& allocation)
	{
		D3D12MA::ALLOCATION_DESC where = {};
		where.HeapType = heap;
		allocation.Reset();
		if (mCaps.mEnhancedBarriers && desc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER)
		{
			// Textures moved by enhanced barriers are made with the state's layout (a legacy state other than COMMON
			// can't be taken up by them)
			D3D12_RESOURCE_DESC1 desc1 = {};
			std::memcpy(&desc1, &desc, sizeof(desc));
			return mAllocator->CreateResource3(&where, &desc1, barrierScope(state).mLayout, clear, 0, nullptr, &allocation, IID_NULL, nullptr);
		}
		return mAllocator->CreateResource(&where, &desc, state, clear, &allocation, IID_NULL, nullptr);
	}

	void D3d12Backend::releaseLater(ComPtr<IUnknown> object)
	{
		if (nullptr != object)
			mFrames[size_t(mFrame)].mRetired.push_back(std::move(object));
	}

	bool D3d12Backend::updateTargets()
	{
		int width = 0;
		int height = 0;
		getOutputSize(width, height);
		if (width <= 0 || height <= 0)
			return nullptr != mBuffers[0];		// (minimised: the old buffers stay)
		if (nullptr != mBuffers[0] && width == mTargetWidth && height == mTargetHeight)
			return true;
		// The buffers must be unused: the GPU idle (the open list hasn't touched them: drawGame is the first)
		waitForGpu();
		for (auto& buffer : mBuffers)
			buffer.Reset();
		HRESULT result = mSwapChain->ResizeBuffers(0, UINT(width), UINT(height), DXGI_FORMAT_UNKNOWN, mSwapFlags);
		D3D12_CPU_DESCRIPTOR_HANDLE handle = mTargetHeap->GetCPUDescriptorHandleForHeapStart();
		for (UINT i = 0; i < BUFFER_COUNT && SUCCEEDED(result); ++i, handle.ptr += mTargetSize)
		{
			result = mSwapChain->GetBuffer(i, IID_PPV_ARGS(&mBuffers[i]));
			if (SUCCEEDED(result))
				mDevice->CreateRenderTargetView(mBuffers[i].Get(), nullptr, handle);
		}
		if (FAILED(result))
		{
			HANAHANU_LOG_WARNING("d3d12 backend: can't make the swap chain's buffers {} x {} (0x{:08x})", width, height, uint32(result));
			for (auto& buffer : mBuffers)
				buffer.Reset();
			return false;
		}
		mTargetWidth = width;
		mTargetHeight = height;
		return true;
	}

	void D3d12Backend::createView(ID3D12Resource* resource, D3D12_CPU_DESCRIPTOR_HANDLE where, bool alpha)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
		view.Format = (nullptr != resource) ? resource->GetDesc().Format : FORMAT;
		view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		view.Texture2D.MipLevels = 1;
		// 0x00RRGGBB in memory is B, G, R, 0: alpha read as one (an extension's other formats as they are)
		view.Shader4ComponentMapping = (view.Format == FORMAT && !alpha)
			? D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(0, 1, 2, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1)
			: D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		mDevice->CreateShaderResourceView(resource, &view, where);
	}

	bool D3d12Backend::makeTexture(Texture& texture, int width, int height)
	{
		releaseLater(texture.mAllocation);		// (perhaps still read by a frame in flight)
		texture = {};
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = UINT64(width);
		desc.Height = UINT(height);
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = FORMAT;
		desc.SampleDesc.Count = 1;
		if (FAILED(createResource(D3D12_HEAP_TYPE_DEFAULT, desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, texture.mAllocation)))
			return false;
		texture.mState = D3D12_RESOURCE_STATE_COPY_DEST;
		texture.mWidth = width;
		texture.mHeight = height;
		return true;
	}

	void D3d12Backend::transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
	{
		if (nullptr != mList7)
		{
			const BarrierScope from = barrierScope(before);
			const BarrierScope to = barrierScope(after);
			D3D12_TEXTURE_BARRIER texture = {};
			texture.SyncBefore = from.mSync;
			texture.SyncAfter = to.mSync;
			texture.AccessBefore = from.mAccess;
			texture.AccessAfter = to.mAccess;
			texture.LayoutBefore = from.mLayout;
			texture.LayoutAfter = to.mLayout;
			texture.pResource = resource;
			texture.Subresources.IndexOrFirstMipLevel = 0xffffffff;		// (all of them)
			const D3D12_BARRIER_GROUP group = { D3D12_BARRIER_TYPE_TEXTURE, 1, {} };
			D3D12_BARRIER_GROUP groups[1] = { group };
			groups[0].pTextureBarriers = &texture;
			mList7->Barrier(1, groups);
			return;
		}
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition.pResource = resource;
		barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrier.Transition.StateBefore = before;
		barrier.Transition.StateAfter = after;
		mList->ResourceBarrier(1, &barrier);
	}

	void D3d12Backend::transition(Texture& texture, D3D12_RESOURCE_STATES state)
	{
		if (texture.mState == state)
			return;
		transition(texture.resource(), texture.mState, state);
		texture.mState = state;
	}

	void D3d12Backend::copyToTexture(Texture& texture, const Framebuffer& image)
	{
		// Through the frame's upload buffer (rows 256-byte aligned, the copy 512), grown when it's too small
		Frame& frame = mFrames[size_t(mFrame)];
		const uint64 pitch = (uint64(image.getWidth()) * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~uint64(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
		const uint64 size = pitch * uint64(image.getHeight());
		uint64 offset = (frame.mUploadUsed + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~uint64(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
		if (offset + size > frame.mUploadSize)
		{
			const uint64 capacity = std::max<uint64>({ size, frame.mUploadSize * 2, uint64(4) << 20 });
			ComPtr<D3D12MA::Allocation> buffer;
			void* mapped = nullptr;
			if (FAILED(createResource(D3D12_HEAP_TYPE_UPLOAD, bufferDesc(capacity), D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, buffer))
				|| FAILED(buffer->GetResource()->Map(0, nullptr, &mapped)))
				return;
			releaseLater(frame.mUpload);		// (this frame's copies from it are still to run)
			frame.mUpload = buffer;
			frame.mUploadMapped = static_cast<uint8*>(mapped);
			frame.mUploadSize = capacity;
			offset = 0;
		}
		for (int y = 0; y < image.getHeight(); ++y)
			std::memcpy(frame.mUploadMapped + offset + uint64(y) * pitch, image.getRow(y), size_t(image.getWidth()) * 4);
		frame.mUploadUsed = offset + size;

		transition(texture, D3D12_RESOURCE_STATE_COPY_DEST);
		D3D12_TEXTURE_COPY_LOCATION source = {};
		source.pResource = frame.mUpload->GetResource();
		source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		source.PlacedFootprint.Offset = offset;
		source.PlacedFootprint.Footprint = { FORMAT, UINT(image.getWidth()), UINT(image.getHeight()), 1, UINT(pitch) };
		D3D12_TEXTURE_COPY_LOCATION destination = {};
		destination.pResource = texture.resource();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		mList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
		transition(texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}

	uint32 D3d12Backend::allocateDescriptor()
	{
		if (mFreeDescriptors.empty())
			return UINT32_MAX;
		const uint32 index = mFreeDescriptors.back();
		mFreeDescriptors.pop_back();
		return index;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE D3d12Backend::cpuDescriptor(uint32 index) const
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle = mShaderHeap->GetCPUDescriptorHandleForHeapStart();
		handle.ptr += SIZE_T(index) * mViewSize;
		return handle;
	}

	D3D12_GPU_DESCRIPTOR_HANDLE D3d12Backend::gpuDescriptor(uint32 index) const
	{
		D3D12_GPU_DESCRIPTOR_HANDLE handle = mShaderHeap->GetGPUDescriptorHandleForHeapStart();
		handle.ptr += UINT64(index) * mViewSize;
		return handle;
	}

	void D3d12Backend::upload(const Framebuffer& image)
	{
		if (nullptr == mDevice || image.getWidth() <= 0 || image.getHeight() <= 0 || nullptr != mGameTexture || !beginRecording())
			return;				// (an extension's texture is the image instead)
		if (image.getWidth() != mImage.mWidth || image.getHeight() != mImage.mHeight)
		{
			if (!makeTexture(mImage, image.getWidth(), image.getHeight()))
				return;
			D3D12_CPU_DESCRIPTOR_HANDLE view = mViewHeap->GetCPUDescriptorHandleForHeapStart();
			view.ptr += SIZE_T(VIEW_IMAGE) * mViewSize;
			createView(mImage.resource(), view, false);
		}
		copyToTexture(mImage, image);
	}

	void D3d12Backend::uploadOverlay(const Framebuffer* overlay)
	{
		mOverlayOn = false;
		if (nullptr == mDevice || nullptr == overlay || overlay->getWidth() <= 0 || overlay->getHeight() <= 0 || !beginRecording())
			return;
		if (overlay->getWidth() != mOverlay.mWidth || overlay->getHeight() != mOverlay.mHeight)
		{
			if (!makeTexture(mOverlay, overlay->getWidth(), overlay->getHeight()))
				return;
			D3D12_CPU_DESCRIPTOR_HANDLE view = mViewHeap->GetCPUDescriptorHandleForHeapStart();
			view.ptr += SIZE_T(VIEW_OVERLAY) * mViewSize;
			createView(mOverlay.resource(), view, true);		// (0xAARRGGBB: its alpha kept)
		}
		copyToTexture(mOverlay, *overlay);
		mOverlayOn = true;
	}

	void D3d12Backend::setGameTexture(ID3D12Resource* texture, int width, int height)
	{
		if (texture != mGameTexture.Get() && nullptr != texture)
		{
			D3D12_CPU_DESCRIPTOR_HANDLE view = mViewHeap->GetCPUDescriptorHandleForHeapStart();
			view.ptr += SIZE_T(VIEW_GAME) * mViewSize;
			createView(texture, view, true);
		}
		releaseLater(mGameTexture);
		mGameTexture = texture;
		mGameWidth = width;
		mGameHeight = height;
	}

	void D3d12Backend::drawGame(const Presentation& presentation)
	{
		if (!beginRecording() || !updateTargets())
			return;
		mBuffer = int(mSwapChain->GetCurrentBackBufferIndex());
		transition(mBuffers[size_t(mBuffer)].Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
		D3D12_CPU_DESCRIPTOR_HANDLE target = mTargetHeap->GetCPUDescriptorHandleForHeapStart();
		target.ptr += SIZE_T(mBuffer) * mTargetSize;
		mList->OMSetRenderTargets(1, &target, FALSE, nullptr);
		static constexpr float BLACK[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		mList->ClearRenderTargetView(target, BLACK, 0, nullptr);
		const D3D12_VIEWPORT viewport = { 0.0f, 0.0f, float(mTargetWidth), float(mTargetHeight), 0.0f, 1.0f };
		const D3D12_RECT scissor = { 0, 0, LONG(mTargetWidth), LONG(mTargetHeight) };
		mList->RSSetViewports(1, &viewport);
		mList->RSSetScissorRects(1, &scissor);
		const bool extension = (nullptr != mGameTexture);
		const int sourceWidth = extension ? mGameWidth : mImage.mWidth;
		const int sourceHeight = extension ? mGameHeight : mImage.mHeight;
		if (!extension && nullptr == mImage.mAllocation)
			return;

		// This frame's pair: the image's view and the overlay's (or none)
		const uint32 pair = uint32(mFrame) * 2;
		D3D12_CPU_DESCRIPTOR_HANDLE views = mViewHeap->GetCPUDescriptorHandleForHeapStart();
		const auto original = [&](uint32 index) { D3D12_CPU_DESCRIPTOR_HANDLE h = views; h.ptr += SIZE_T(index) * mViewSize; return h; };
		mDevice->CopyDescriptorsSimple(1, cpuDescriptor(pair), original(extension ? VIEW_GAME : VIEW_IMAGE), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		mDevice->CopyDescriptorsSimple(1, cpuDescriptor(pair + 1), original(mOverlayOn ? VIEW_OVERLAY : VIEW_NONE), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		const Rect rect = computeGameRect(mTargetWidth, mTargetHeight, sourceWidth, sourceHeight, presentation);
		const D3D12_VIEWPORT game = { rect.mX, rect.mY, rect.mWidth, rect.mHeight, 0.0f, 1.0f };
		D3dPresentConstants constants;
		constants.mSize[0] = float(sourceWidth);
		constants.mSize[1] = float(sourceHeight);
		constants.mPixelArt = (presentation.mFilter == FilterMode::PixelArt) ? 1 : 0;
		constants.mOverlayOn = mOverlayOn ? 1 : 0;
		constants.mShader = int32(presentation.mShader);
		constants.mLinear = (presentation.mFilter == FilterMode::Nearest) ? 0 : 1;
		constants.mImageIndex = pair;
		constants.mOverlayIndex = pair + 1;
		ID3D12DescriptorHeap* const heaps[] = { mShaderHeap.Get() };
		mList->SetDescriptorHeaps(1, heaps);
		mList->SetGraphicsRootSignature(mRootSignature.Get());
		mList->SetPipelineState(mPipeline.Get());
		mList->SetGraphicsRoot32BitConstants(0, sizeof(constants) / 4, &constants, 0);
		if (!mCaps.mBindless)
			mList->SetGraphicsRootDescriptorTable(1, gpuDescriptor(pair));
		mList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		mList->RSSetViewports(1, &game);
		mList->DrawInstanced(4, 1, 0, 0);
		mList->RSSetViewports(1, &viewport);
	}

	void D3d12Backend::present()
	{
		if (nullptr == mSwapChain || !beginRecording())
			return;
		if (mBuffer >= 0)
			transition(mBuffers[size_t(mBuffer)].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
		mBuffer = -1;
		Frame& frame = mFrames[size_t(mFrame)];
		if (nullptr != mQueries)
		{
			mList->EndQuery(mQueries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(mFrame) * 2 + 1);
			mList->ResolveQueryData(mQueries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(mFrame) * 2, 2, mQueryReadback->GetResource(), UINT64(mFrame) * 16);
			frame.mTimed = true;
		}
		submit();
		logDebugMessages<D3D12_MESSAGE>(mInfoQueue.Get(), "d3d12");
		// Without V-Sync: tearing where allowed (docs/GRAPHICS_BACKENDS.md 4.2)
		const bool tearing = !mVSync && (mSwapFlags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;
		const HRESULT result = mSwapChain->Present(mVSync ? 1 : 0, tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
		if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)
			logDeviceRemoved();
		mQueue->Signal(mFence.Get(), ++mFenceValue);
		frame.mFenceValue = mFenceValue;
		mFrame = (mFrame + 1) % FRAME_COUNT;
		++mPresented;
		mAllocator->SetCurrentFrameIndex(UINT(mPresented));		// (D3D12MA's budget fetched again)
		checkBudget();
		finishFrame(mFrames[size_t(mFrame)]);		// (the frame two before: its allocator and upload buffer free again)
		// Until the swap chain can take the next frame (the frame-latency waitable object): part of the CPU's wait
		if (nullptr != mFrameLatency)
		{
			const auto started = std::chrono::steady_clock::now();
			WaitForSingleObjectEx(mFrameLatency, 1000, TRUE);
			mWaitMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		}
		mCpuWaitMs = mWaitMs;
		mWaitMs = 0.0;
	}

	void D3d12Backend::logDeviceRemoved()
	{
		if (mDeviceRemoved)
			return;
		mDeviceRemoved = true;
		HANAHANU_LOG_WARNING("d3d12 backend: the device was lost (0x{:08x})", uint32(mDevice->GetDeviceRemovedReason()));
		ComPtr<ID3D12DeviceRemovedExtendedData> dred;
		if (FAILED(mDevice.As(&dred)))
			return;
		const auto name = [](const char* narrow, const wchar_t* wide)
		{
			if (nullptr != narrow)
				return std::string(narrow);
			std::string ascii;		// (our names are ASCII: setDebugName)
			for (; nullptr != wide && *wide != 0; ++wide)
				ascii += char(*wide);
			return ascii.empty() ? std::string("unnamed") : ascii;
		};
		// The command lists the GPU hadn't finished: how far each got and the operation it stopped at
		D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs = {};
		if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput(&breadcrumbs)))
			for (const D3D12_AUTO_BREADCRUMB_NODE* node = breadcrumbs.pHeadAutoBreadcrumbNode; nullptr != node; node = node->pNext)
			{
				const uint32 done = (nullptr != node->pLastBreadcrumbValue) ? *node->pLastBreadcrumbValue : 0;
				if (done >= node->BreadcrumbCount)
					continue;
				HANAHANU_LOG_WARNING("d3d12 backend: DRED: \"{}\" on \"{}\" stopped at operation {} of {} (D3D12_AUTO_BREADCRUMB_OP {})",
					name(node->pCommandListDebugNameA, node->pCommandListDebugNameW), name(node->pCommandQueueDebugNameA,
					node->pCommandQueueDebugNameW), done, node->BreadcrumbCount, int(node->pCommandHistory[done]));
			}
		D3D12_DRED_PAGE_FAULT_OUTPUT fault = {};
		if (SUCCEEDED(dred->GetPageFaultAllocationOutput(&fault)) && fault.PageFaultVA != 0)
		{
			HANAHANU_LOG_WARNING("d3d12 backend: DRED: page fault at 0x{:x}", uint64(fault.PageFaultVA));
			for (const D3D12_DRED_ALLOCATION_NODE* node = fault.pHeadExistingAllocationNode; nullptr != node; node = node->pNext)
				HANAHANU_LOG_WARNING("d3d12 backend: DRED:   there: \"{}\"", name(node->ObjectNameA, node->ObjectNameW));
			for (const D3D12_DRED_ALLOCATION_NODE* node = fault.pHeadRecentFreedAllocationNode; nullptr != node; node = node->pNext)
				HANAHANU_LOG_WARNING("d3d12 backend: DRED:   freed recently: \"{}\"", name(node->ObjectNameA, node->ObjectNameW));
		}
	}

	bool D3d12Backend::getGpuMemory(uint64& usage, uint64& budget) const
	{
		if (nullptr == mAllocator)
			return false;
		D3D12MA::Budget local = {};
		mAllocator->GetBudget(&local, nullptr);
		usage = local.UsageBytes;
		budget = local.BudgetBytes;
		return true;
	}

	bool D3d12Backend::readOutput(Framebuffer& image)
	{
		// Copied out of the render target: what's recorded so far submitted and waited for, the list opened again
		if (mBuffer < 0 || !mRecording)
			return false;
		ID3D12Resource* const buffer = mBuffers[size_t(mBuffer)].Get();
		const D3D12_RESOURCE_DESC desc = buffer->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
		UINT64 size = 0;
		mDevice->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &size);
		ComPtr<D3D12MA::Allocation> readback;
		if (FAILED(createResource(D3D12_HEAP_TYPE_READBACK, bufferDesc(size), D3D12_RESOURCE_STATE_COPY_DEST, nullptr, readback)))
			return false;
		transition(buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
		D3D12_TEXTURE_COPY_LOCATION source = {};
		source.pResource = buffer;
		source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		D3D12_TEXTURE_COPY_LOCATION destination = {};
		destination.pResource = readback->GetResource();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		destination.PlacedFootprint = footprint;
		mList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
		transition(buffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
		submit();
		waitForGpu();
		// The same allocator again (the GPU is done with it); the render target bound again for what follows
		Frame& frame = mFrames[size_t(mFrame)];
		if (FAILED(frame.mAllocator->Reset()) || FAILED(mList->Reset(frame.mAllocator.Get(), nullptr)))
			return false;
		mRecording = true;
		D3D12_CPU_DESCRIPTOR_HANDLE target = mTargetHeap->GetCPUDescriptorHandleForHeapStart();
		target.ptr += SIZE_T(mBuffer) * mTargetSize;
		mList->OMSetRenderTargets(1, &target, FALSE, nullptr);

		void* mapped = nullptr;
		const D3D12_RANGE range = { 0, SIZE_T(size) };
		if (FAILED(readback->GetResource()->Map(0, &range, &mapped)))
			return false;
		image.resize(int(desc.Width), int(desc.Height));
		for (int y = 0; y < int(desc.Height); ++y)
		{
			const uint32* row = reinterpret_cast<const uint32*>(static_cast<const uint8*>(mapped) + footprint.Offset + size_t(y) * footprint.Footprint.RowPitch);
			uint32* out = image.getRow(y);
			for (int x = 0; x < int(desc.Width); ++x)
				out[x] = row[x] & 0x00ffffffu;		// (B8G8R8A8: 0xAARRGGBB in a little-endian word)
		}
		const D3D12_RANGE written = { 0, 0 };
		readback->GetResource()->Unmap(0, &written);
		return true;
	}

	bool D3d12Backend::startImGui()
	{
		if (!ImGui_ImplSDL3_InitForD3D(mWindow))
			return false;
		ImGui_ImplDX12_InitInfo info;
		info.Device = mDevice.Get();
		info.CommandQueue = mQueue.Get();
		info.NumFramesInFlight = FRAME_COUNT;
		info.RTVFormat = FORMAT;
		info.DSVFormat = DXGI_FORMAT_UNKNOWN;
		info.UserData = this;
		info.SrvDescriptorHeap = mShaderHeap.Get();
		info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* init, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
		{
			auto* const self = static_cast<D3d12Backend*>(init->UserData);
			const uint32 index = self->allocateDescriptor();
			IM_ASSERT(index != UINT32_MAX && "d3d12 backend: the shader-visible heap is full");
			*cpu = self->cpuDescriptor(index);
			*gpu = self->gpuDescriptor(index);
		};
		info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* init, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE)
		{
			// (ImGui frees a texture's descriptor after its frames in flight)
			auto* const self = static_cast<D3d12Backend*>(init->UserData);
			self->mFreeDescriptors.push_back(uint32((cpu.ptr - self->mShaderHeap->GetCPUDescriptorHandleForHeapStart().ptr) / self->mViewSize));
		};
		if (!ImGui_ImplDX12_Init(&info))
		{
			ImGui_ImplSDL3_Shutdown();
			return false;
		}
		mImGui = true;
		return true;
	}

	void D3d12Backend::stopImGui()
	{
		if (!mImGui)
			return;
		waitForGpu();
		ImGui_ImplDX12_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		mImGui = false;
	}

	void D3d12Backend::newImGuiFrame()
	{
		ImGui_ImplDX12_NewFrame();
		ImGui_ImplSDL3_NewFrame();
	}

	void D3d12Backend::renderImGui()
	{
		// (into the render target drawGame bound, with the heap ImGui's descriptors are in)
		if (!mRecording || mBuffer < 0)
			return;
		ID3D12DescriptorHeap* const heaps[] = { mShaderHeap.Get() };
		mList->SetDescriptorHeaps(1, heaps);
		ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), mList.Get());
	}

	uint64 D3d12Backend::createTexture(int width, int height)
	{
		// Shortcut: ImGui's own (linear) sampler draws it, as on the vulkan backend
		if (nullptr == mDevice || width <= 0 || height <= 0 || !beginRecording())
			return 0;
		DevTexture texture;
		texture.mDescriptor = allocateDescriptor();
		if (texture.mDescriptor == UINT32_MAX)
			return 0;
		if (!makeTexture(texture.mTexture, width, height))
		{
			mFreeDescriptors.push_back(texture.mDescriptor);
			return 0;
		}
		createView(texture.mTexture.resource(), cpuDescriptor(texture.mDescriptor), false);
		transition(texture.mTexture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);		// (readable before its first update)
		const uint64 id = gpuDescriptor(texture.mDescriptor).ptr;
		mDevTextures[id] = std::move(texture);
		return id;
	}

	bool D3d12Backend::updateTexture(uint64 id, const Framebuffer& image)
	{
		const auto found = mDevTextures.find(id);
		if (found == mDevTextures.end() || image.getWidth() != found->second.mTexture.mWidth
			|| image.getHeight() != found->second.mTexture.mHeight || !beginRecording())
			return false;
		copyToTexture(found->second.mTexture, image);
		return true;
	}

	void D3d12Backend::destroyTexture(uint64 id)
	{
		const auto found = mDevTextures.find(id);
		if (found == mDevTextures.end())
			return;
		// Perhaps still read by a frame in flight (or this pass's dev UI): freed when this frame is done
		releaseLater(found->second.mTexture.mAllocation);
		mFrames[size_t(mFrame)].mRetiredDescriptors.push_back(found->second.mDescriptor);
		mDevTextures.erase(found);
	}

}
