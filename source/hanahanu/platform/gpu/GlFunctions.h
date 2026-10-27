/*
*	Our own declarations of the OpenGL subset the backends and the engines' renderers use (OpenGL 3.3 core and OpenGL ES 3.0 have all of it; no loader
*	library, docs/rendering.md "Dependencies"): the types, the constants and the functions, loaded through
*	SDL_GL_GetProcAddress into one table for the current context.
*
*	  GlFunctions gl;  if (!gl.load(&error)) ...;  gl.Clear(GL_COLOR_BUFFER_BIT);
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <string>

#if defined(_WIN32)
	#define HANAHANU_GL_API __stdcall
#else
	#define HANAHANU_GL_API
#endif


namespace hanahanu::platform::gpu
{

	using GLenum = unsigned int;
	using GLuint = unsigned int;
	using GLint = int;
	using GLsizei = int;
	using GLfloat = float;
	using GLchar = char;
	using GLboolean = unsigned char;
	using GLbitfield = unsigned int;
	using GLubyte = unsigned char;
	using GLuint64 = unsigned long long;

	inline constexpr GLenum GL_NO_ERROR = 0;
	inline constexpr GLenum GL_ZERO = 0;
	inline constexpr GLenum GL_ONE = 1;
	inline constexpr GLboolean GL_FALSE = 0;
	inline constexpr GLboolean GL_TRUE = 1;
	inline constexpr GLenum GL_POINTS = 0x0000;
	inline constexpr GLenum GL_LINES = 0x0001;
	inline constexpr GLenum GL_LINE_STRIP = 0x0003;
	inline constexpr GLenum GL_TRIANGLES = 0x0004;
	inline constexpr GLenum GL_TRIANGLE_STRIP = 0x0005;
	inline constexpr GLenum GL_TRIANGLE_FAN = 0x0006;
	inline constexpr GLenum GL_DEPTH_BUFFER_BIT = 0x0100;
	inline constexpr GLenum GL_NEVER = 0x0200;			// … GL_ALWAYS 0x0207, Direct3D's compare order
	inline constexpr GLenum GL_SRC_COLOR = 0x0300;
	inline constexpr GLenum GL_ONE_MINUS_SRC_COLOR = 0x0301;
	inline constexpr GLenum GL_SRC_ALPHA = 0x0302;
	inline constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
	inline constexpr GLenum GL_DST_ALPHA = 0x0304;
	inline constexpr GLenum GL_ONE_MINUS_DST_ALPHA = 0x0305;
	inline constexpr GLenum GL_DST_COLOR = 0x0306;
	inline constexpr GLenum GL_ONE_MINUS_DST_COLOR = 0x0307;
	inline constexpr GLenum GL_SRC_ALPHA_SATURATE = 0x0308;
	inline constexpr GLenum GL_FRONT = 0x0404;
	inline constexpr GLenum GL_BACK = 0x0405;
	inline constexpr GLenum GL_CCW = 0x0901;
	inline constexpr GLenum GL_CULL_FACE = 0x0B44;
	inline constexpr GLenum GL_DEPTH_TEST = 0x0B71;
	inline constexpr GLenum GL_BLEND = 0x0BE2;
	inline constexpr GLenum GL_SCISSOR_TEST = 0x0C11;
	inline constexpr GLenum GL_UNPACK_ROW_LENGTH = 0x0CF2;
	inline constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;
	inline constexpr GLenum GL_PACK_ALIGNMENT = 0x0D05;
	inline constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
	inline constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
	inline constexpr GLenum GL_UNSIGNED_SHORT = 0x1403;
	inline constexpr GLenum GL_FLOAT = 0x1406;
	inline constexpr GLenum GL_INT = 0x1404;
	inline constexpr GLenum GL_RED = 0x1903;
	inline constexpr GLenum GL_GREEN = 0x1904;
	inline constexpr GLenum GL_BLUE = 0x1905;
	inline constexpr GLenum GL_ALPHA = 0x1906;
	inline constexpr GLenum GL_RGBA = 0x1908;
	inline constexpr GLenum GL_VENDOR = 0x1F00;
	inline constexpr GLenum GL_RENDERER = 0x1F01;
	inline constexpr GLenum GL_VERSION = 0x1F02;
	inline constexpr GLenum GL_EXTENSIONS = 0x1F03;
	inline constexpr GLenum GL_MAJOR_VERSION = 0x821B;
	inline constexpr GLenum GL_MINOR_VERSION = 0x821C;
	inline constexpr GLenum GL_NUM_EXTENSIONS = 0x821D;
	inline constexpr GLenum GL_CONTEXT_FLAGS = 0x821E;
	inline constexpr GLint GL_CONTEXT_FLAG_DEBUG_BIT = 0x2;
	inline constexpr GLenum GL_DEBUG_OUTPUT_SYNCHRONOUS = 0x8242;
	inline constexpr GLenum GL_DEBUG_OUTPUT = 0x92E0;
	inline constexpr GLenum GL_DEBUG_SEVERITY_HIGH = 0x9146;
	inline constexpr GLenum GL_DEBUG_SEVERITY_MEDIUM = 0x9147;
	inline constexpr GLenum GL_DEBUG_SEVERITY_LOW = 0x9148;
	inline constexpr GLenum GL_NEAREST = 0x2600;
	inline constexpr GLenum GL_LINEAR = 0x2601;
	inline constexpr GLenum GL_LINEAR_MIPMAP_NEAREST = 0x2701;
	inline constexpr GLenum GL_LINEAR_MIPMAP_LINEAR = 0x2703;
	inline constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
	inline constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
	inline constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
	inline constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
	inline constexpr GLenum GL_TEXTURE_MAX_ANISOTROPY = 0x84FE;			// (4.6 / ARB_ or EXT_texture_filter_anisotropic)
	inline constexpr GLenum GL_MAX_TEXTURE_MAX_ANISOTROPY = 0x84FF;
	inline constexpr GLenum GL_REPEAT = 0x2901;
	inline constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000;
	inline constexpr GLenum GL_FUNC_ADD = 0x8006;
	inline constexpr GLenum GL_MIN = 0x8007;
	inline constexpr GLenum GL_MAX = 0x8008;
	inline constexpr GLenum GL_FUNC_SUBTRACT = 0x800A;
	inline constexpr GLenum GL_FUNC_REVERSE_SUBTRACT = 0x800B;
	inline constexpr GLenum GL_POLYGON_OFFSET_FILL = 0x8037;
	inline constexpr GLenum GL_RGBA8 = 0x8058;
	inline constexpr GLenum GL_QUERY_RESULT = 0x8866;
	inline constexpr GLenum GL_QUERY_RESULT_AVAILABLE = 0x8867;
	inline constexpr GLenum GL_TIME_ELAPSED = 0x88BF;
	inline constexpr GLenum GL_GPU_DISJOINT = 0x8FBB;			// (EXT_disjoint_timer_query, OpenGL ES)
	inline constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
	inline constexpr GLenum GL_DEPTH_COMPONENT24 = 0x81A6;
	inline constexpr GLenum GL_MIRRORED_REPEAT = 0x8370;
	inline constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
	inline constexpr GLenum GL_ELEMENT_ARRAY_BUFFER = 0x8893;
	inline constexpr GLenum GL_STREAM_DRAW = 0x88E0;
	inline constexpr GLenum GL_TEXTURE0 = 0x84C0;
	inline constexpr GLenum GL_R8UI = 0x8232;
	inline constexpr GLenum GL_R32I = 0x8235;
	inline constexpr GLenum GL_TEXTURE_SWIZZLE_R = 0x8E42;
	inline constexpr GLenum GL_TEXTURE_SWIZZLE_G = 0x8E43;
	inline constexpr GLenum GL_TEXTURE_SWIZZLE_B = 0x8E44;
	inline constexpr GLenum GL_TEXTURE_SWIZZLE_A = 0x8E45;
	inline constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
	inline constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
	inline constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
	inline constexpr GLenum GL_LINK_STATUS = 0x8B82;
	inline constexpr GLenum GL_INFO_LOG_LENGTH = 0x8B84;
	inline constexpr GLenum GL_SHADING_LANGUAGE_VERSION = 0x8B8C;
	inline constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
	inline constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0;
	inline constexpr GLenum GL_DEPTH_ATTACHMENT = 0x8D00;
	inline constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
	inline constexpr GLenum GL_RENDERBUFFER = 0x8D41;
	inline constexpr GLenum GL_RGBA32I = 0x8D82;
	inline constexpr GLenum GL_RED_INTEGER = 0x8D94;
	inline constexpr GLenum GL_RGBA_INTEGER = 0x8D99;

	// name, return type, parameters
	#define HANAHANU_GL_FUNCTIONS(X) \
		X(GetError, GLenum, (void)) \
		X(GetString, const GLubyte*, (GLenum name)) \
		X(Enable, void, (GLenum cap)) \
		X(Disable, void, (GLenum cap)) \
		X(Viewport, void, (GLint x, GLint y, GLsizei width, GLsizei height)) \
		X(ClearColor, void, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
		X(Clear, void, (GLbitfield mask)) \
		X(PixelStorei, void, (GLenum name, GLint value)) \
		X(GenTextures, void, (GLsizei count, GLuint* textures)) \
		X(DeleteTextures, void, (GLsizei count, const GLuint* textures)) \
		X(BindTexture, void, (GLenum target, GLuint texture)) \
		X(ActiveTexture, void, (GLenum unit)) \
		X(TexParameteri, void, (GLenum target, GLenum name, GLint value)) \
		X(TexImage2D, void, (GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels)) \
		X(TexSubImage2D, void, (GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels)) \
		X(CreateShader, GLuint, (GLenum type)) \
		X(DeleteShader, void, (GLuint shader)) \
		X(ShaderSource, void, (GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* lengths)) \
		X(CompileShader, void, (GLuint shader)) \
		X(GetShaderiv, void, (GLuint shader, GLenum name, GLint* value)) \
		X(GetShaderInfoLog, void, (GLuint shader, GLsizei size, GLsizei* length, GLchar* log)) \
		X(CreateProgram, GLuint, (void)) \
		X(DeleteProgram, void, (GLuint program)) \
		X(AttachShader, void, (GLuint program, GLuint shader)) \
		X(LinkProgram, void, (GLuint program)) \
		X(GetProgramiv, void, (GLuint program, GLenum name, GLint* value)) \
		X(GetProgramInfoLog, void, (GLuint program, GLsizei size, GLsizei* length, GLchar* log)) \
		X(UseProgram, void, (GLuint program)) \
		X(GetUniformLocation, GLint, (GLuint program, const GLchar* name)) \
		X(Uniform1i, void, (GLint location, GLint value)) \
		X(Uniform2f, void, (GLint location, GLfloat x, GLfloat y)) \
		X(Uniform4i, void, (GLint location, GLint x, GLint y, GLint z, GLint w)) \
		X(GenVertexArrays, void, (GLsizei count, GLuint* arrays)) \
		X(DeleteVertexArrays, void, (GLsizei count, const GLuint* arrays)) \
		X(BindVertexArray, void, (GLuint array)) \
		X(BindFramebuffer, void, (GLenum target, GLuint framebuffer)) \
		X(GenFramebuffers, void, (GLsizei count, GLuint* framebuffers)) \
		X(DeleteFramebuffers, void, (GLsizei count, const GLuint* framebuffers)) \
		X(FramebufferTexture2D, void, (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
		X(CheckFramebufferStatus, GLenum, (GLenum target)) \
		X(DrawArrays, void, (GLenum mode, GLint first, GLsizei count)) 		X(DrawElements, void, (GLenum mode, GLsizei count, GLenum type, const void* indices)) 		X(Scissor, void, (GLint x, GLint y, GLsizei width, GLsizei height)) 		X(BlendFunc, void, (GLenum source, GLenum destination)) 		X(BlendEquation, void, (GLenum mode)) 		X(DepthFunc, void, (GLenum function)) 		X(DepthMask, void, (GLboolean flag)) 		X(CullFace, void, (GLenum mode)) 		X(FrontFace, void, (GLenum mode)) 		X(PolygonOffset, void, (GLfloat factor, GLfloat units)) 		X(GenBuffers, void, (GLsizei count, GLuint* buffers)) 		X(DeleteBuffers, void, (GLsizei count, const GLuint* buffers)) 		X(BindBuffer, void, (GLenum target, GLuint buffer)) 		X(BufferData, void, (GLenum target, ptrdiff_t size, const void* data, GLenum usage)) 		X(VertexAttribPointer, void, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)) 		X(EnableVertexAttribArray, void, (GLuint index)) 		X(GenRenderbuffers, void, (GLsizei count, GLuint* renderbuffers)) 		X(DeleteRenderbuffers, void, (GLsizei count, const GLuint* renderbuffers)) 		X(BindRenderbuffer, void, (GLenum target, GLuint renderbuffer)) 		X(RenderbufferStorage, void, (GLenum target, GLenum format, GLsizei width, GLsizei height)) 		X(FramebufferRenderbuffer, void, (GLenum target, GLenum attachment, GLenum renderbufferTarget, GLuint renderbuffer)) 		X(GenerateMipmap, void, (GLenum target)) 		X(Uniform1f, void, (GLint location, GLfloat x)) 		X(Uniform4f, void, (GLint location, GLfloat x, GLfloat y, GLfloat z, GLfloat w)) 		X(Uniform1iv, void, (GLint location, GLsizei count, const GLint* values)) 		X(UniformMatrix4fv, void, (GLint location, GLsizei count, GLboolean transpose, const GLfloat* values)) \
		X(ReadPixels, void, (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels))

	using GLDEBUGPROC = void (HANAHANU_GL_API*)(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
		const GLchar* message, const void* user);

	inline constexpr GLenum GL_DEBUG_SOURCE_APPLICATION = 0x824A;
	// Persistent mapping, sync objects, samplers (the 4.x paths: docs/GRAPHICS_BACKENDS.md 3.3)
	using GLsync = struct __GLsync*;
	inline constexpr GLbitfield GL_MAP_WRITE_BIT = 0x0002;
	inline constexpr GLbitfield GL_MAP_PERSISTENT_BIT = 0x0040;
	inline constexpr GLbitfield GL_MAP_COHERENT_BIT = 0x0080;
	inline constexpr GLenum GL_SYNC_GPU_COMMANDS_COMPLETE = 0x9117;
	inline constexpr GLbitfield GL_SYNC_FLUSH_COMMANDS_BIT = 0x0001;
	inline constexpr GLenum GL_TIMEOUT_EXPIRED = 0x911B;
	inline constexpr GLenum GL_WAIT_FAILED = 0x911D;
	inline constexpr GLenum GL_SHADER_BINARY_FORMAT_SPIR_V = 0x9551;

	// Optional: timer queries (OpenGL 3.3; not in OpenGL ES 3.0), the version and extension queries, the debug output and
	// groups (OpenGL 4.3 / KHR_debug), buffer storage (4.4 / ARB_buffer_storage) with mapping and sync objects (3.0, 3.2),
	// base-vertex draws (3.2), immutable textures (4.2 / ARB_texture_storage; ES 3.0), sampler objects (3.3; ES 3.0) and
	// the float parameters anisotropic filtering takes,
	// anisotropic filtering's float parameters (1.0 / 1.1), direct state access (4.5 / ARB_direct_state_access, the textures' part), SPIR-V shaders (4.6 / ARB_gl_spirv:
	// glSpecializeShaderARB loaded where the core name is missing), invalidating a framebuffer (4.3; ES 3.0); null where missing
	#define HANAHANU_GL_OPTIONAL_FUNCTIONS(X) \
		X(GetIntegerv, void, (GLenum name, GLint* values)) \
		X(GetStringi, const GLubyte*, (GLenum name, GLuint index)) \
		X(DebugMessageCallback, void, (GLDEBUGPROC callback, const void* user)) \
		X(PushDebugGroup, void, (GLenum source, GLuint id, GLsizei length, const GLchar* message)) \
		X(PopDebugGroup, void, ()) \
		X(BufferStorage, void, (GLenum target, ptrdiff_t size, const void* data, GLbitfield flags)) \
		X(MapBufferRange, void*, (GLenum target, ptrdiff_t offset, ptrdiff_t length, GLbitfield access)) \
		X(FenceSync, GLsync, (GLenum condition, GLbitfield flags)) \
		X(ClientWaitSync, GLenum, (GLsync sync, GLbitfield flags, GLuint64 timeout)) \
		X(DeleteSync, void, (GLsync sync)) \
		X(DrawElementsBaseVertex, void, (GLenum mode, GLsizei count, GLenum type, const void* indices, GLint baseVertex)) \
		X(TexStorage2D, void, (GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height)) \
		X(GenSamplers, void, (GLsizei count, GLuint* samplers)) \
		X(DeleteSamplers, void, (GLsizei count, const GLuint* samplers)) \
		X(BindSampler, void, (GLuint unit, GLuint sampler)) \
		X(SamplerParameteri, void, (GLuint sampler, GLenum name, GLint value)) \
		X(SamplerParameterf, void, (GLuint sampler, GLenum name, GLfloat value)) \
		X(TexParameterf, void, (GLenum target, GLenum name, GLfloat value)) \
		X(GetFloatv, void, (GLenum name, GLfloat* values)) \
		X(GenQueries, void, (GLsizei count, GLuint* queries)) \
		X(DeleteQueries, void, (GLsizei count, const GLuint* queries)) \
		X(BeginQuery, void, (GLenum target, GLuint query)) \
		X(EndQuery, void, (GLenum target)) \
		X(GetQueryObjectiv, void, (GLuint query, GLenum name, GLint* value)) \
		X(GetQueryObjectui64v, void, (GLuint query, GLenum name, GLuint64* value)) 		X(InvalidateFramebuffer, void, (GLenum target, GLsizei count, const GLenum* attachments)) 		X(CreateTextures, void, (GLenum target, GLsizei count, GLuint* textures)) 		X(TextureParameteri, void, (GLuint texture, GLenum name, GLint value)) 		X(TextureStorage2D, void, (GLuint texture, GLsizei levels, GLenum format, GLsizei width, GLsizei height)) 		X(TextureSubImage2D, void, (GLuint texture, GLint level, GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels)) 		X(BindTextureUnit, void, (GLuint unit, GLuint texture)) 		X(ShaderBinary, void, (GLsizei count, const GLuint* shaders, GLenum format, const void* binary, GLsizei length)) 		X(SpecializeShader, void, (GLuint shader, const GLchar* entry, GLuint constantCount, const GLuint* indices, const GLuint* values))

	struct GlFunctions
	{
		#define HANAHANU_GL_MEMBER(name, result, parameters) result (HANAHANU_GL_API* name) parameters = nullptr;
		HANAHANU_GL_FUNCTIONS(HANAHANU_GL_MEMBER)
		HANAHANU_GL_OPTIONAL_FUNCTIONS(HANAHANU_GL_MEMBER)
		#undef HANAHANU_GL_MEMBER

		// From the current context; false with the first missing function's name (the optional ones may stay null)
		bool load(std::string* outError);
		bool hasTimerQueries() const		{ return nullptr != GetQueryObjectui64v && nullptr != BeginQuery; }
	};

}
