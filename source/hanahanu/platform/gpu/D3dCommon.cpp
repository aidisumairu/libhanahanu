/*
*	The Direct3D backends' common parts (see D3dCommon.h).
*/

#include "hanahanu/platform/gpu/D3dCommon.h"
#include "hanahanu/platform/gpu/D3dPresentRules.h"

#include <SDL3/SDL.h>
#include <d3dcompiler.h>

#include <windows.h>


namespace hanahanu::platform::gpu
{

	namespace
	{
		// A quad over the viewport from the vertex number (no vertex buffer, a 4-vertex strip); texture row 0 at the top
		const char* const VERTEX_SHADER = R"(
struct Output
{
	float4 position : SV_Position;
	float2 uv : TEXCOORD0;
};
Output main(uint id : SV_VertexID)
{
	float2 corner = float2(float(id & 1), float(id >> 1));
	Output output;
	output.uv = float2(corner.x, 1.0 - corner.y);
	output.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
	return output;
}
)";

		const char* const PIXEL_DECLARATIONS = R"(
cbuffer PresentConstants : register(b0)
{
	float2 uSize;
	int uPixelArt;
	int uOverlayOn;
	int uShader;
	int uLinear;
};
Texture2D uImage : register(t0);
Texture2D uOverlay : register(t1);
SamplerState uNearest : register(s0);
SamplerState uLinearSampler : register(s1);
float4 sampleImage(float2 uv)		{ return (uLinear != 0) ? uImage.Sample(uLinearSampler, uv) : uImage.Sample(uNearest, uv); }
float4 sampleOverlay(float2 uv)		{ return (uLinear != 0) ? uOverlay.Sample(uLinearSampler, uv) : uOverlay.Sample(uNearest, uv); }
#define PRESENT_SIZE uSize
#define PRESENT_PIXEL_ART uPixelArt
#define PRESENT_SHADER uShader
#define PRESENT_OVERLAY_ON uOverlayOn
)";

		const char* const PIXEL_MAIN = R"(
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
	return presentPixel(uv, position.x);
}
)";

		bool compile(const std::string& source, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& code, std::string* outError)
		{
			Microsoft::WRL::ComPtr<ID3DBlob> errors;
			const HRESULT result = D3DCompile(source.data(), source.size(), "present", nullptr, nullptr, "main", target,
				D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
			if (SUCCEEDED(result))
				return true;
			*outError = std::string(target) + ": " + ((nullptr != errors)
				? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : "D3DCompile failed");
			return false;
		}
	}

	bool compilePresentShaders(Microsoft::WRL::ComPtr<ID3DBlob>& vertex, Microsoft::WRL::ComPtr<ID3DBlob>& pixel, std::string* outError)
	{
		return compile(VERTEX_SHADER, "vs_5_0", vertex, outError)
			&& compile(std::string(PIXEL_DECLARATIONS) + PRESENT_RULES_HLSL + PIXEL_MAIN, "ps_5_0", pixel, outError);
	}

	void* getWindowHwnd(SDL_Window* window)
	{
		return SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
	}

	std::string getAdapterName(IDXGIAdapter* adapter)
	{
		DXGI_ADAPTER_DESC desc = {};
		if (nullptr == adapter || FAILED(adapter->GetDesc(&desc)))
			return "?";
		const int length = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
		if (length <= 1)
			return "?";
		std::string name(size_t(length - 1), '\0');
		WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name.data(), length, nullptr, nullptr);
		return name;
	}

}
