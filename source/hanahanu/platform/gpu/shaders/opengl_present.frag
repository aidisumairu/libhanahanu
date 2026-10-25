// The opengl backend's presentation for its SPIR-V path (OpenGL 4.6 / ARB_gl_spirv): the game's image scaled into the
// viewport by the shared rules (present_rules.glsl); the parameters as uniforms at fixed locations (OpenGlBackend.cpp
// SPIRV_LOCATIONS), the textures on units 0 and 1
#version 450
#extension GL_GOOGLE_include_directive : require

layout(binding = 0) uniform sampler2D uImage;
layout(binding = 1) uniform sampler2D uOverlay;
layout(location = 0) uniform vec2 uSize;
layout(location = 1) uniform int uPixelArt;
layout(location = 2) uniform int uOverlayOn;
layout(location = 3) uniform int uShader;

#define PRESENT_SIZE uSize
#define PRESENT_PIXEL_ART uPixelArt
#define PRESENT_SHADER uShader
#define PRESENT_OVERLAY_ON uOverlayOn

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

#include "present_rules.glsl"

void main()
{
	oColor = presentPixel(vUv, gl_FragCoord.x);
}
