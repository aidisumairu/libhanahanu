/*
*	What the Direct3D backends (d3d11, d3d12; Windows only) share: the presentation shader's constants (the shader is
*	shaders/d3d_present.hlsl, compiled at build time: DXBC for d3d11, DXIL for d3d12), the window's HWND, the adapter's
*	name, the debug layer's messages.
*/

#pragma once

#include "hanahanu/core/Log.h"
#include "hanahanu/core/Types.h"

#include <d3d12.h>
#include <d3dcommon.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;


namespace hanahanu::platform::gpu
{

	// The presentation's constants (b0; 16-byte aligned for a constant buffer)
	struct D3dPresentConstants
	{
		float mSize[2] = {};		// the image's size
		int32 mPixelArt = 0;
		int32 mOverlayOn = 0;
		int32 mShader = 0;
		int32 mLinear = 0;			// the sampler: s1 if not 0, else s0
		uint32 mImageIndex = 0;		// d3d12 bindless: the image's and the overlay's views in the shader-visible heap
		uint32 mOverlayIndex = 0;
	};
	static_assert(sizeof(D3dPresentConstants) == 32);

	void* getWindowHwnd(SDL_Window* window);			// HWND; null if SDL has none
	std::string getAdapterName(IDXGIAdapter* adapter);	// e.g. "NVIDIA GeForce ...", in UTF-8

	// The debug layer: on in Debug builds (docs/GRAPHICS_BACKENDS.md 2.5), and in any build with HANAHANU_D3D_DEBUG set
	bool wantDebugLayer();

	// The environment variable set and not "0"
	bool isEnvSet(const char* name);
	// WARP asked for: HANAHANU_WARP set in the environment (not "0")
	bool wantWarp();
	// The DXGI factory (1.2 at least: the d3d11 floor) and its version ("DXGI 1.6" …); the adapter: WARP when asked for
	// (DXGI 1.4's EnumWarpAdapter), else the high-performance one when the factory can say (DXGI 1.6), else null (the
	// default adapter)
	bool createFactory(Microsoft::WRL::ComPtr<IDXGIFactory2>& factory, std::string& version);
	Microsoft::WRL::ComPtr<IDXGIAdapter1> pickAdapter(IDXGIFactory2* factory);
	bool supportsTearing(IDXGIFactory2* factory);		// DXGI 1.5's ALLOW_TEARING, queried

	// A root signature from a version 1.0 description, serialized as 1.1 where the device supports it (its defaults: static
	// descriptors, data static while set at execute; docs/GRAPHICS_BACKENDS.md 5.3), else as 1.0
	HRESULT createRootSignature(ID3D12Device* device, const D3D12_ROOT_SIGNATURE_DESC& desc, bool version11,
		Microsoft::WRL::ComPtr<ID3D12RootSignature>& signature);
	bool supportsRootSignature11(ID3D12Device* device);

	// A name the debug layer, PIX and RenderDoc show (D3D11: SetPrivateData; D3D12: SetName)
	template<typename Object>
	void setDebugName(Object* object, const char* name);

	// The debug layer's stored messages (Message: D3D11_MESSAGE / D3D12_MESSAGE, InfoQueue: their queue) logged and
	// cleared; null: none (the layer is on with the environment variable HANAHANU_D3D_DEBUG)
	template<typename Message, typename InfoQueue>
	void logDebugMessages(InfoQueue* queue, const char* backend)
	{
		if (nullptr == queue)
			return;
		const uint64 count = queue->GetNumStoredMessages();
		std::vector<uint64> storage;
		for (uint64 i = 0; i < count; ++i)
		{
			SIZE_T size = 0;
			if (FAILED(queue->GetMessage(i, nullptr, &size)) || size < sizeof(Message))
				continue;
			storage.assign((size + 7) / 8, 0);
			auto* const message = reinterpret_cast<Message*>(storage.data());
			if (SUCCEEDED(queue->GetMessage(i, message, &size)) && nullptr != message->pDescription)
				HANAHANU_LOG_WARNING("{} debug layer: {}", backend, message->pDescription);
		}
		queue->ClearStoredMessages();
	}

	template<typename Object>
	void setDebugName(Object* object, const char* name)
	{
		if (nullptr == object)
			return;
		if constexpr (requires { object->SetName(L""); })
		{
			std::wstring wide(name, name + std::char_traits<char>::length(name));		// (ASCII names)
			object->SetName(wide.c_str());
		}
		else
			object->SetPrivateData(WKPDID_D3DDebugObjectName, UINT(std::char_traits<char>::length(name)), name);
	}

}
