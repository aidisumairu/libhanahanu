// The vulkan backend's quad over the viewport from the vertex number (no vertex buffer); uv (0, 0) at the top left
#version 450

layout(location = 0) out vec2 vUv;

void main()
{
	vec2 corner = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
	vUv = corner;
	gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
