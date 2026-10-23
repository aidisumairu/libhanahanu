/*
*	What the Direct3D backends (d3d11, d3d12; Windows only) share: the presentation shader (a quad from the vertex number
*	and shaders/present_rules.hlsl) compiled at run time with D3DCompile (as the opengl backends compile their GLSL), its
*	constants, the window's HWND and the adapter's name.
*
*	The shader's bindings: the constants at b0, the game's image at t0, the overlay at t1, a nearest sampler at s0 and a
*	linear one at s1 (the constants pick one).
*/

#pragma once

#include "hanahanu/core/Log.h"
#include "hanahanu/core/Types.h"

#include <d3dcommon.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <string>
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
		int32 mPad[2] = {};
	};
	static_assert(sizeof(D3dPresentConstants) == 32);

	// The vertex and pixel shaders' bytecode (vs_5_0 / ps_5_0), null with *outError set if they don't compile
	bool compilePresentShaders(Microsoft::WRL::ComPtr<ID3DBlob>& vertex, Microsoft::WRL::ComPtr<ID3DBlob>& pixel, std::string* outError);

	void* getWindowHwnd(SDL_Window* window);			// HWND; null if SDL has none
	std::string getAdapterName(IDXGIAdapter* adapter);	// e.g. "NVIDIA GeForce ...", in UTF-8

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

}
