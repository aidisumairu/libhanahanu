// The vulkan backend's presentation: the game's image (or the frame pass's output) scaled into the viewport by the
// shared rules (present_rules.glsl: the filters, the screen shaders, the message overlay); the parameters as push
// constants (VulkanBackend.cpp PresentParameters)
#version 450
#extension GL_GOOGLE_include_directive : require

layout(binding = 0) uniform sampler2D uImage;
layout(binding = 1) uniform sampler2D uOverlay;

layout(push_constant) uniform PresentParameters
{
	vec2 size;
	int pixelArt;
	int overlayOn;
	int shader;
	int rotation;
} p;

#define PRESENT_SIZE p.size
#define PRESENT_PIXEL_ART p.pixelArt
#define PRESENT_SHADER p.shader
#define PRESENT_OVERLAY_ON p.overlayOn

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

#include "present_rules.glsl"

void main()
{
	// The window's x, before the pre-rotation (the CRT's mask columns; only its phase matters)
	float column = (p.rotation == 1) ? gl_FragCoord.y : (p.rotation == 2) ? -gl_FragCoord.x : (p.rotation == 3) ? -gl_FragCoord.y : gl_FragCoord.x;
	oColor = presentPixel(vUv, column);
}
