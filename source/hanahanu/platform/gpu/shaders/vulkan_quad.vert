// The vulkan backend's quad over the viewport from the vertex number (no vertex buffer); uv (0, 0) at the top left
#version 450

// The present's parameters (vulkan_present.frag): the rotation only
layout(push_constant) uniform PresentParameters
{
	layout(offset = 20) int rotation;		// pre-rotation, quarter turns clockwise: the image turned in the viewport
} p;

layout(location = 0) out vec2 vUv;

void main()
{
	vec2 corner = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
	if (p.rotation == 1)
		vUv = vec2(corner.y, 1.0 - corner.x);
	else if (p.rotation == 2)
		vUv = 1.0 - corner;
	else if (p.rotation == 3)
		vUv = vec2(1.0 - corner.y, corner.x);
	else
		vUv = corner;
	gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
