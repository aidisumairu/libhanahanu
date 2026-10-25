/*
*	The "d3d11" backend (see D3d11Backend.h).
*/

#include "hanahanu/platform/gpu/D3d11Backend.h"
#include "hanahanu/platform/gpu/D3dCommon.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <d3d11_4.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_sdl3.h>

#include <chrono>
#include <cstring>
#include <format>
#include <string>


namespace
{
	#include "hanahanu/platform/gpu/d3d_present_vs_dxbc.h"
	#include "hanahanu/platform/gpu/d3d_present_ps_dxbc.h"
}


namespace hanahanu::platform::gpu
{

	using Microsoft::WRL::ComPtr;

	bool D3d11Backend::create(SDL_Window* window, bool vsync)
	{
		mWindow = window;
		mVSync = vsync;
		const HWND hwnd = static_cast<HWND>(getWindowHwnd(window));
		const auto fail = [this](const std::string& what, HRESULT result)
		{
			HANAHANU_LOG_WARNING("d3d11 backend: {} (0x{:08x})", what, uint32(result));
			destroy();
			return false;
		};
		if (nullptr == hwnd)
			return fail("the window has no HWND", E_FAIL);

		// The factory (DXGI 1.2 at least) and the adapter (the high-performance one where DXGI 1.6 can say)
		ComPtr<IDXGIFactory2> factory;
		std::string dxgi;
		if (!createFactory(factory, dxgi))
			return fail("no DXGI 1.2 factory", E_FAIL);
		const ComPtr<IDXGIAdapter1> preferred = pickAdapter(factory.Get());

		// The device: feature level 11_1, or the floor 11_0 (docs/GRAPHICS_BACKENDS.md 1, 4.1); the debug layer in Debug
		// builds when it's installed
		static constexpr D3D_FEATURE_LEVEL LEVELS[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
		D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
		const D3D_DRIVER_TYPE driver = (nullptr != preferred) ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
		const auto createDevice = [&](UINT flags)
		{
			HRESULT r = D3D11CreateDevice(preferred.Get(), driver, nullptr, flags, LEVELS, UINT(std::size(LEVELS)), D3D11_SDK_VERSION,
				&mDevice, &level, &mContext);
			if (r == E_INVALIDARG)		// (a Direct3D 11.0 runtime doesn't know 11_1)
				r = D3D11CreateDevice(preferred.Get(), driver, nullptr, flags, LEVELS + 1, 1, D3D11_SDK_VERSION, &mDevice, &level, &mContext);
			return r;
		};
		HRESULT result = createDevice(wantDebugLayer() ? D3D11_CREATE_DEVICE_DEBUG : 0);
		if (FAILED(result) && wantDebugLayer())
		{
			HANAHANU_LOG_WARNING("d3d11 backend: no debug layer (Windows' Graphics Tools aren't installed: 0x{:08x})", uint32(result));
			result = createDevice(0);
		}
		if (FAILED(result))
			return fail("can't create the device", result);
		if (SUCCEEDED(mDevice.As(&mInfoQueue)))
			HANAHANU_LOG_INFO("d3d11 backend: the debug layer is on, its messages logged at each present");
		if (FAILED(mContext.As(&mAnnotation)))
			mAnnotation.Reset();			// (the Direct3D 11.0 runtime: no markers)

		// The capabilities (docs/GRAPHICS_BACKENDS.md 2.1, 4.1): the highest device interface, the optional features
		// queried, the tier from them
		ComPtr<ID3D11Device1> device1;
		ComPtr<ID3D11Device3> device3;
		ComPtr<ID3D11Device5> device5;
		const int interfaceVersion = SUCCEEDED(mDevice.As(&device5)) ? 5 : SUCCEEDED(mDevice.As(&device3)) ? 3
			: SUCCEEDED(mDevice.As(&device1)) ? 1 : 0;
		D3D11_FEATURE_DATA_D3D11_OPTIONS options = {};
		mDevice->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options));
		ComPtr<ID3D11Fence> fence;
		BackendCaps caps;
		caps.mComputeShaders = true;									// (feature level 11_0)
		caps.mConstantBufferOffsets = options.ConstantBufferOffsetting && options.MapNoOverwriteOnDynamicConstantBuffer;	// (a ring needs both)
		caps.mTimelineSync = nullptr != device5 && SUCCEEDED(device5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
		caps.mTearing = supportsTearing(factory.Get());
		caps.mShaderModel = 0x50;
		caps.mTier = (caps.mConstantBufferOffsets && caps.mTimelineSync && caps.mTearing) ? Tier::Modern
			: (level >= D3D_FEATURE_LEVEL_11_1 && caps.mConstantBufferOffsets) ? Tier::Mid : Tier::Floor;
		caps.mApi = std::format("feature level {}, ID3D11Device{}, {}", (level >= D3D_FEATURE_LEVEL_11_1) ? "11_1" : "11_0",
			(interfaceVersion > 0) ? std::to_string(interfaceVersion) : "", dxgi);
		BackendCaps floor;					// feature level 11_0 on the Direct3D 11.0 runtime, DXGI 1.2
		floor.mComputeShaders = true;
		floor.mShaderModel = 0x50;
		setCaps(std::move(caps), std::move(floor));

		// The swap chain: flip model, discard (Windows 10) else sequential (docs/GRAPHICS_BACKENDS.md 4.2); tearing allowed
		// without V-Sync where supported; a frame-latency waitable object (present() waits on it, timed)
		DXGI_SWAP_CHAIN_DESC1 desc = {};
		desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		mSwapFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (mCaps.mTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
		desc.Flags = mSwapFlags;
		result = factory->CreateSwapChainForHwnd(mDevice.Get(), hwnd, &desc, nullptr, nullptr, &mSwapChain);
		if (FAILED(result))
		{
			desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
			result = factory->CreateSwapChainForHwnd(mDevice.Get(), hwnd, &desc, nullptr, nullptr, &mSwapChain);
		}
		if (FAILED(result))
			return fail("can't create the swap chain", result);
		factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);		// (fullscreen is the window's, borderless)
		ComPtr<IDXGISwapChain2> swapChain2;
		if (SUCCEEDED(mSwapChain.As(&swapChain2)))
			mFrameLatency = swapChain2->GetFrameLatencyWaitableObject();

		// The presentation's shaders (compiled at build time) and states, made once here: none while drawing
		const auto started = std::chrono::steady_clock::now();
		D3D11_BUFFER_DESC constants = { sizeof(D3dPresentConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
		D3D11_SAMPLER_DESC sampler = {};
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampler.MaxLOD = D3D11_FLOAT32_MAX;
		sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
		D3D11_SAMPLER_DESC linear = sampler;
		sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		linear.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		D3D11_RASTERIZER_DESC rasterizer = {};
		rasterizer.FillMode = D3D11_FILL_SOLID;
		rasterizer.CullMode = D3D11_CULL_NONE;
		rasterizer.DepthClipEnable = TRUE;
		if (FAILED(result = mDevice->CreateVertexShader(D3D_PRESENT_VS_DXBC, sizeof(D3D_PRESENT_VS_DXBC), nullptr, &mVertexShader))
			|| FAILED(result = mDevice->CreatePixelShader(D3D_PRESENT_PS_DXBC, sizeof(D3D_PRESENT_PS_DXBC), nullptr, &mPixelShader))
			|| FAILED(result = mDevice->CreateBuffer(&constants, nullptr, &mConstants))
			|| FAILED(result = mDevice->CreateSamplerState(&sampler, &mNearest))
			|| FAILED(result = mDevice->CreateSamplerState(&linear, &mLinear))
			|| FAILED(result = mDevice->CreateRasterizerState(&rasterizer, &mRasterizer)))
			return fail("can't create the presentation's objects", result);
		setDebugName(mVertexShader.Get(), "present vertex shader");
		setDebugName(mPixelShader.Get(), "present pixel shader");
		setDebugName(mConstants.Get(), "present constants");
		HANAHANU_LOG_INFO("d3d11 backend: the presentation's shaders (compiled at build time) and states made in {:.1f} ms",
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());

		D3D11_QUERY_DESC disjoint = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, timestamp = { D3D11_QUERY_TIMESTAMP, 0 };
		for (Timing& timing : mTimings)
		{
			if (FAILED(mDevice->CreateQuery(&disjoint, &timing.mDisjoint)) || FAILED(mDevice->CreateQuery(&timestamp, &timing.mStart))
				|| FAILED(mDevice->CreateQuery(&timestamp, &timing.mEnd)))
				timing = {};
		}

		ComPtr<IDXGIDevice> dxgiDevice;
		ComPtr<IDXGIAdapter> adapter;
		if (SUCCEEDED(mDevice.As(&dxgiDevice)))
			dxgiDevice->GetAdapter(&adapter);
		mDescription = std::format("Direct3D 11 (feature level {}, {})", (level >= D3D_FEATURE_LEVEL_11_1) ? "11_1" : "11_0",
			getAdapterName(adapter.Get()));
		return updateTarget();
	}

	void D3d11Backend::destroy()
	{
		if (nullptr == mDevice)
			return;
		if (mImGui)
			stopImGui();
		destroyExtension();
		if (nullptr != mContext)
		{
			mContext->ClearState();
			mContext->Flush();
		}
		for (ID3D11ShaderResourceView* view : mDevTextures)		// (a dev texture of an older generation is gone)
			view->Release();
		mDevTextures.clear();
		mInfoQueue.Reset();
		mGameTexture.Reset();
		mGameWidth = mGameHeight = 0;
		mTimings = {};
		mTimingActive = -1;
		mTimingNext = 0;
		mGpuMs = -1.0;
		mImage = {};
		mOverlay = {};
		mOverlayOn = false;
		mRasterizer.Reset();
		mLinear.Reset();
		mNearest.Reset();
		mConstants.Reset();
		mPixelShader.Reset();
		mVertexShader.Reset();
		mTarget.Reset();
		mTargetWidth = mTargetHeight = 0;
		if (nullptr != mFrameLatency)
			CloseHandle(mFrameLatency);
		mFrameLatency = nullptr;
		mSwapFlags = 0;
		mSwapChain.Reset();
		mAnnotation.Reset();
		mContext.Reset();
		mDevice.Reset();
		mCaps = {};
		mWindow = nullptr;
		advanceGeneration();
	}

	bool D3d11Backend::setVSync(bool enabled)
	{
		mVSync = enabled;		// (Present's interval)
		return true;
	}

	void D3d11Backend::getOutputSize(int& width, int& height) const
	{
		width = 0;
		height = 0;
		if (nullptr != mWindow)
			SDL_GetWindowSizeInPixels(mWindow, &width, &height);
	}

	bool D3d11Backend::updateTarget()
	{
		int width = 0;
		int height = 0;
		getOutputSize(width, height);
		if (width <= 0 || height <= 0)
			return nullptr != mTarget;			// (minimised: the old buffers stay)
		if (nullptr != mTarget && width == mTargetWidth && height == mTargetHeight)
			return true;
		mContext->OMSetRenderTargets(0, nullptr, nullptr);
		mTarget.Reset();
		HRESULT result = mSwapChain->ResizeBuffers(0, UINT(width), UINT(height), DXGI_FORMAT_UNKNOWN, mSwapFlags);
		ComPtr<ID3D11Texture2D> buffer;
		if (SUCCEEDED(result))
			result = mSwapChain->GetBuffer(0, IID_PPV_ARGS(&buffer));
		if (SUCCEEDED(result))
			result = mDevice->CreateRenderTargetView(buffer.Get(), nullptr, &mTarget);
		if (FAILED(result))
		{
			HANAHANU_LOG_WARNING("d3d11 backend: can't make the swap chain's buffers {} x {} (0x{:08x})", width, height, uint32(result));
			return false;
		}
		mTargetWidth = width;
		mTargetHeight = height;
		return true;
	}

	bool D3d11Backend::makeTexture(Texture& texture, int width, int height, DXGI_FORMAT format)
	{
		texture = {};
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = UINT(width);
		desc.Height = UINT(height);
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(mDevice->CreateTexture2D(&desc, nullptr, &texture.mTexture))
			|| FAILED(mDevice->CreateShaderResourceView(texture.mTexture.Get(), nullptr, &texture.mView)))
		{
			texture = {};
			return false;
		}
		texture.mWidth = width;
		texture.mHeight = height;
		return true;
	}

	void D3d11Backend::upload(const Framebuffer& image)
	{
		if (nullptr == mDevice || image.getWidth() <= 0 || image.getHeight() <= 0 || nullptr != mGameTexture)
			return;				// (an extension's texture is the image instead)
		startTiming();
		// 0x00RRGGBB in memory is B, G, R, 0: B8G8R8X8 (alpha read as one)
		if ((image.getWidth() != mImage.mWidth || image.getHeight() != mImage.mHeight)
			&& !makeTexture(mImage, image.getWidth(), image.getHeight(), DXGI_FORMAT_B8G8R8X8_UNORM))
			return;
		mContext->UpdateSubresource(mImage.mTexture.Get(), 0, nullptr, image.getPixels(), UINT(image.getWidth()) * 4, 0);
	}

	void D3d11Backend::drawGame(const Presentation& presentation)
	{
		startTiming();
		if (!updateTarget())
			return;
		ID3D11RenderTargetView* const target = mTarget.Get();
		mContext->OMSetRenderTargets(1, &target, nullptr);
		mContext->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
		mContext->OMSetDepthStencilState(nullptr, 0);
		static constexpr float BLACK[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		mContext->ClearRenderTargetView(target, BLACK);
		const bool extension = (nullptr != mGameTexture);
		ID3D11ShaderResourceView* const source = extension ? mGameTexture.Get() : mImage.mView.Get();
		const int sourceWidth = extension ? mGameWidth : mImage.mWidth;
		const int sourceHeight = extension ? mGameHeight : mImage.mHeight;
		D3D11_VIEWPORT viewport = { 0.0f, 0.0f, float(mTargetWidth), float(mTargetHeight), 0.0f, 1.0f };
		if (nullptr == source)
		{
			mContext->RSSetViewports(1, &viewport);
			return;
		}

		const Rect rect = computeGameRect(mTargetWidth, mTargetHeight, sourceWidth, sourceHeight, presentation);
		const D3D11_VIEWPORT game = { rect.mX, rect.mY, rect.mWidth, rect.mHeight, 0.0f, 1.0f };
		D3dPresentConstants constants;
		constants.mSize[0] = float(sourceWidth);
		constants.mSize[1] = float(sourceHeight);
		constants.mPixelArt = (presentation.mFilter == FilterMode::PixelArt) ? 1 : 0;
		constants.mOverlayOn = mOverlayOn ? 1 : 0;
		constants.mShader = int32(presentation.mShader);
		constants.mLinear = (presentation.mFilter == FilterMode::Nearest) ? 0 : 1;
		mContext->UpdateSubresource(mConstants.Get(), 0, nullptr, &constants, 0, 0);

		mContext->IASetInputLayout(nullptr);
		mContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		mContext->VSSetShader(mVertexShader.Get(), nullptr, 0);
		mContext->PSSetShader(mPixelShader.Get(), nullptr, 0);
		mContext->GSSetShader(nullptr, nullptr, 0);
		ID3D11Buffer* const buffer = mConstants.Get();
		mContext->PSSetConstantBuffers(0, 1, &buffer);
		ID3D11ShaderResourceView* const views[2] = { source, mOverlayOn ? mOverlay.mView.Get() : nullptr };
		mContext->PSSetShaderResources(0, 2, views);
		ID3D11SamplerState* const samplers[2] = { mNearest.Get(), mLinear.Get() };
		mContext->PSSetSamplers(0, 2, samplers);
		mContext->RSSetState(mRasterizer.Get());
		mContext->RSSetViewports(1, &game);
		mContext->Draw(4, 0);
		// Unbound for the extension's next pass, which may draw into its texture
		ID3D11ShaderResourceView* const none[2] = {};
		mContext->PSSetShaderResources(0, 2, none);
		mContext->RSSetViewports(1, &viewport);
	}

	void D3d11Backend::setGameTexture(ID3D11ShaderResourceView* texture, int width, int height)
	{
		mGameTexture = texture;
		mGameWidth = width;
		mGameHeight = height;
	}

	void D3d11Backend::beginMarker(const char* name)
	{
		if (nullptr == mAnnotation)
			return;
		const std::wstring wide(name, name + std::strlen(name));		// (the names are ASCII)
		mAnnotation->BeginEvent(wide.c_str());
	}

	void D3d11Backend::endMarker()
	{
		if (nullptr != mAnnotation)
			mAnnotation->EndEvent();
	}

	void D3d11Backend::startTiming()
	{
		if (nullptr == mContext || mTimingActive >= 0)
			return;
		Timing& timing = mTimings[size_t(mTimingNext)];
		if (nullptr == timing.mDisjoint || timing.mPending)
			return;
		mTimingActive = mTimingNext;
		mTimingNext = (mTimingNext + 1) % QUERY_COUNT;
		mContext->Begin(timing.mDisjoint.Get());
		mContext->End(timing.mStart.Get());
	}

	void D3d11Backend::endTiming()
	{
		if (mTimingActive >= 0)
		{
			Timing& timing = mTimings[size_t(mTimingActive)];
			mContext->End(timing.mEnd.Get());
			mContext->End(timing.mDisjoint.Get());
			timing.mPending = true;
			mTimingActive = -1;
		}
		for (Timing& timing : mTimings)
		{
			if (!timing.mPending)
				continue;
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
			UINT64 start = 0, end = 0;
			if (mContext->GetData(timing.mDisjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
				|| mContext->GetData(timing.mStart.Get(), &start, sizeof(start), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
				|| mContext->GetData(timing.mEnd.Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
				continue;
			if (!disjoint.Disjoint && disjoint.Frequency != 0)
				mGpuMs = double(end - start) * 1000.0 / double(disjoint.Frequency);
			timing.mPending = false;
		}
	}

	void D3d11Backend::present()
	{
		if (nullptr == mSwapChain)
			return;
		endTiming();
		logDebugMessages<D3D11_MESSAGE>(mInfoQueue.Get(), "d3d11");
		// Without V-Sync: tearing where allowed (docs/GRAPHICS_BACKENDS.md 4.2)
		const bool tearing = !mVSync && (mSwapFlags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;
		const HRESULT result = mSwapChain->Present(mVSync ? 1 : 0, tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
		if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)
			HANAHANU_LOG_WARNING("d3d11 backend: the device was lost (0x{:08x})", uint32(mDevice->GetDeviceRemovedReason()));
		// Until the swap chain can take the next frame (the frame-latency waitable object): the CPU's wait, timed
		mCpuWaitMs = -1.0;
		if (nullptr != mFrameLatency)
		{
			const auto started = std::chrono::steady_clock::now();
			WaitForSingleObjectEx(mFrameLatency, 1000, TRUE);
			mCpuWaitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		}
	}

	void D3d11Backend::uploadOverlay(const Framebuffer* overlay)
	{
		mOverlayOn = false;
		if (nullptr == mDevice || nullptr == overlay || overlay->getWidth() <= 0 || overlay->getHeight() <= 0)
			return;
		// 0xAARRGGBB: B8G8R8A8
		if ((overlay->getWidth() != mOverlay.mWidth || overlay->getHeight() != mOverlay.mHeight)
			&& !makeTexture(mOverlay, overlay->getWidth(), overlay->getHeight(), DXGI_FORMAT_B8G8R8A8_UNORM))
			return;
		mContext->UpdateSubresource(mOverlay.mTexture.Get(), 0, nullptr, overlay->getPixels(), UINT(overlay->getWidth()) * 4, 0);
		mOverlayOn = true;
	}

	bool D3d11Backend::readOutput(Framebuffer& image)
	{
		if (nullptr == mTarget)
			return false;
		ComPtr<ID3D11Resource> buffer;
		mTarget->GetResource(&buffer);
		D3D11_TEXTURE2D_DESC desc = {};
		ComPtr<ID3D11Texture2D> texture;
		if (FAILED(buffer.As(&texture)))
			return false;
		texture->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;
		ComPtr<ID3D11Texture2D> staging;
		if (FAILED(mDevice->CreateTexture2D(&desc, nullptr, &staging)))
			return false;
		mContext->CopyResource(staging.Get(), texture.Get());
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		if (FAILED(mContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
			return false;
		image.resize(int(desc.Width), int(desc.Height));
		for (int y = 0; y < int(desc.Height); ++y)
		{
			const uint32* row = reinterpret_cast<const uint32*>(static_cast<const uint8*>(mapped.pData) + size_t(y) * mapped.RowPitch);
			uint32* out = image.getRow(y);
			for (int x = 0; x < int(desc.Width); ++x)
				out[x] = row[x] & 0x00ffffffu;		// (B8G8R8A8: 0xAARRGGBB in a little-endian word)
		}
		mContext->Unmap(staging.Get(), 0);
		return true;
	}

	bool D3d11Backend::startImGui()
	{
		if (!ImGui_ImplSDL3_InitForD3D(mWindow))
			return false;
		if (!ImGui_ImplDX11_Init(mDevice.Get(), mContext.Get()))
		{
			ImGui_ImplSDL3_Shutdown();
			return false;
		}
		mImGui = true;
		return true;
	}

	void D3d11Backend::stopImGui()
	{
		if (!mImGui)
			return;
		ImGui_ImplDX11_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		mImGui = false;
	}

	void D3d11Backend::newImGuiFrame()
	{
		ImGui_ImplDX11_NewFrame();
		ImGui_ImplSDL3_NewFrame();
	}

	void D3d11Backend::renderImGui()
	{
		// (into the render target drawGame bound)
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
	}

	uint64 D3d11Backend::createTexture(int width, int height)
	{
		// The view is ImGui's texture id; it keeps its texture alive. Shortcut: ImGui's own (linear) sampler draws it, as
		// on the vulkan backend; nearest needs a draw callback per image
		Texture texture;
		if (nullptr == mDevice || width <= 0 || height <= 0 || !makeTexture(texture, width, height, DXGI_FORMAT_B8G8R8X8_UNORM))
			return 0;
		ID3D11ShaderResourceView* const view = texture.mView.Detach();
		mDevTextures.insert(view);
		return reinterpret_cast<uint64>(view);
	}

	bool D3d11Backend::updateTexture(uint64 texture, const Framebuffer& image)
	{
		auto* const view = reinterpret_cast<ID3D11ShaderResourceView*>(texture);
		if (nullptr == mDevice || !mDevTextures.contains(view))
			return false;
		ComPtr<ID3D11Resource> resource;
		view->GetResource(&resource);
		ComPtr<ID3D11Texture2D> texture2d;
		D3D11_TEXTURE2D_DESC desc = {};
		if (FAILED(resource.As(&texture2d)))
			return false;
		texture2d->GetDesc(&desc);
		if (int(desc.Width) != image.getWidth() || int(desc.Height) != image.getHeight())
			return false;
		mContext->UpdateSubresource(resource.Get(), 0, nullptr, image.getPixels(), UINT(image.getWidth()) * 4, 0);
		return true;
	}

	void D3d11Backend::destroyTexture(uint64 texture)
	{
		auto* const view = reinterpret_cast<ID3D11ShaderResourceView*>(texture);
		if (mDevTextures.erase(view) != 0)
			view->Release();
	}

}
