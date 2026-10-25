// The Direct3D backends' presentation (D3d11Backend, D3d12Backend): the game's image scaled into the viewport by the
// shared rules (present_rules.hlsl), compiled at build time (cmake/HanahanuHlsl.cmake: DXBC for d3d11, DXIL for d3d12).
// Bindings: the constants at b0 (D3dCommon.h's D3dPresentConstants; root constants on d3d12), the game's image at t0,
// the overlay at t1, a nearest sampler at s0 and a linear one at s1 (the constants pick one). With BINDLESS (d3d12's
// Shader Model 6.6 variant) the two textures come from the heap by the constants' indices, no table.

struct Varyings
{
	float4 position : SV_Position;
	float2 uv : TEXCOORD0;
};

// A quad over the viewport from the vertex number (no vertex buffer, a 4-vertex strip); texture row 0 at the top
Varyings VSMain(uint id : SV_VertexID)
{
	float2 corner = float2(float(id & 1), float(id >> 1));
	Varyings output;
	output.uv = float2(corner.x, 1.0 - corner.y);
	output.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
	return output;
}

cbuffer PresentConstants : register(b0)
{
	float2 uSize;
	int uPixelArt;
	int uOverlayOn;
	int uShader;
	int uLinear;
	uint uImageIndex;
	uint uOverlayIndex;
};
#if defined(BINDLESS)
Texture2D getImage()			{ Texture2D image = ResourceDescriptorHeap[uImageIndex]; return image; }
Texture2D getOverlay()			{ Texture2D overlay = ResourceDescriptorHeap[uOverlayIndex]; return overlay; }
#define uImage getImage()
#define uOverlay getOverlay()
#else
Texture2D uImage : register(t0);
Texture2D uOverlay : register(t1);
#endif
SamplerState uNearest : register(s0);
SamplerState uLinearSampler : register(s1);

float4 sampleImage(float2 uv)		{ return (uLinear != 0) ? uImage.Sample(uLinearSampler, uv) : uImage.Sample(uNearest, uv); }
float4 sampleOverlay(float2 uv)		{ return (uLinear != 0) ? uOverlay.Sample(uLinearSampler, uv) : uOverlay.Sample(uNearest, uv); }
#define PRESENT_SIZE uSize
#define PRESENT_PIXEL_ART uPixelArt
#define PRESENT_SHADER uShader
#define PRESENT_OVERLAY_ON uOverlayOn

#include "present_rules.hlsl"

float4 PSMain(Varyings input) : SV_Target
{
	return presentPixel(input.uv, input.position.x);
}
