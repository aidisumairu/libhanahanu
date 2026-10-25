// The opengl backend's quad over the viewport from the vertex number (no vertex buffer), for its SPIR-V path (OpenGL 4.6 /
// ARB_gl_spirv; OpenGlBackend.cpp has the GLSL one for the others); texture row 0 at the top
#version 450

layout(location = 0) out vec2 vUv;

void main()
{
	vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
	vUv = vec2(corner.x, 1.0 - corner.y);
	gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
