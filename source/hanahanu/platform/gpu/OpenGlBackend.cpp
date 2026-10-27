/*
*	The OpenGL backends (see OpenGlBackend.h).
*/

#include "hanahanu/platform/gpu/OpenGlBackend.h"
#include "hanahanu/platform/gpu/GlPresentRules.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <bit>
#include <cstdint>
#include <cstring>
#include <format>
#include <string_view>
#include <type_traits>
#include <vector>


namespace hanahanu::platform::gpu
{

	namespace
	{
		#include "hanahanu/platform/gpu/shaders/spirv/opengl_quad.vert.h"
		#include "hanahanu/platform/gpu/shaders/spirv/opengl_present.frag.h"

		// A quad over the viewport from the vertex number (no vertex buffer); texture row 0 at the top
		const char* const VERTEX_SHADER = R"(
out vec2 vUv;
void main()
{
	vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
	vUv = vec2(corner.x, 1.0 - corner.y);
	gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

		// The parameters of shaders/present_rules.glsl (the rules themselves: GlPresentRules.h, made from that file)
		const char* const FRAGMENT_DECLARATIONS = R"(
uniform sampler2D uImage;
uniform sampler2D uOverlay;
uniform vec2 uSize;
uniform int uPixelArt;
uniform int uOverlayOn;
uniform int uShader;
#define PRESENT_SIZE uSize
#define PRESENT_PIXEL_ART uPixelArt
#define PRESENT_SHADER uShader
#define PRESENT_OVERLAY_ON uOverlayOn
in vec2 vUv;
out vec4 oColor;
)";

		const char* const FRAGMENT_MAIN = R"(
void main()
{
	oColor = presentPixel(vUv, gl_FragCoord.x);
}
)";

		// The shader if it compiled, else 0 with its log
		GLuint checkShader(GlFunctions& gl, GLuint shader, std::string* outError)
		{
			GLint status = 0;
			gl.GetShaderiv(shader, GL_COMPILE_STATUS, &status);
			if (status == 0)
			{
				GLint length = 0;
				gl.GetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
				std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
				gl.GetShaderInfoLog(shader, length, nullptr, log.data());
				*outError = "shader: " + log;
				gl.DeleteShader(shader);
				return 0;
			}
			return shader;
		}

		GLuint compileShader(GlFunctions& gl, GLenum type, const std::string& source, std::string* outError)
		{
			const GLuint shader = gl.CreateShader(type);
			const GLchar* text = source.c_str();
			gl.ShaderSource(shader, 1, &text, nullptr);
			gl.CompileShader(shader);
			return checkShader(gl, shader, outError);
		}

		// From SPIR-V (glslangValidator -G: OpenGL's), its main specialized
		template <size_t SIZE>
		GLuint loadSpirv(GlFunctions& gl, GLenum type, const uint32_t (&code)[SIZE], std::string* outError)
		{
			const GLuint shader = gl.CreateShader(type);
			gl.ShaderBinary(1, &shader, GL_SHADER_BINARY_FORMAT_SPIR_V, code, GLsizei(sizeof(code)));
			gl.SpecializeShader(shader, "main", 0, nullptr, nullptr);
			return checkShader(gl, shader, outError);
		}
	}

	namespace
	{
		void HANAHANU_GL_API logDebugMessage(GLenum, GLenum, GLuint id, GLenum severity, GLsizei, const GLchar* message, const void*)
		{
			if (severity == GL_DEBUG_SEVERITY_HIGH)
				HANAHANU_LOG_ERROR("OpenGL debug output ({}): {}", id, message);
			else if (severity == GL_DEBUG_SEVERITY_MEDIUM || severity == GL_DEBUG_SEVERITY_LOW)
				HANAHANU_LOG_WARNING("OpenGL debug output ({}): {}", id, message);
		}
	}

	void OpenGlBackend::prepareWindow()
	{
		SDL_GL_ResetAttributes();
#if defined(__ANDROID__)
		mEs = true;
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
		mEs = false;
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
	}

	bool OpenGlBackend::create(SDL_Window* window, bool vsync)
	{
		mWindow = window;
		// The highest core context first (docs/GRAPHICS_BACKENDS.md 3.1: 4.6 down to the 3.3 floor; the floor only when
		// forced), a debug context in Debug builds (and with HANAHANU_GL_DEBUG); OpenGL ES 3.0 as prepareWindow set it
#if !defined(NDEBUG)
		const bool debug = true;
#else
		const bool debug = nullptr != SDL_getenv("HANAHANU_GL_DEBUG");
#endif
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, debug ? SDL_GL_CONTEXT_DEBUG_FLAG : 0);
		SDL_GLContext context = nullptr;
		static constexpr int VERSIONS[][2] = { { 4, 6 }, { 4, 5 }, { 4, 3 }, { 4, 1 }, { 3, 3 } };
		for (const auto& [major, minor] : VERSIONS)
		{
			if (!mEs && !(isFloorForced() && major > 3))
			{
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
			}
			context = SDL_GL_CreateContext(window);
			if (nullptr != context || mEs)
				break;
		}
		if (nullptr == context)
		{
			HANAHANU_LOG_WARNING("{} backend: can't create the OpenGL{} context: {}", getBackendName(mType), mEs ? " ES 3.0" : " 3.3", SDL_GetError());
			return false;
		}
		mContext = context;
		SDL_GL_MakeCurrent(window, context);
		std::string error;
		if (!mGl.load(&error))
		{
			HANAHANU_LOG_WARNING("{} backend: {}", getBackendName(mType), error);
			destroy();
			return false;
		}
		const auto text = [this](GLenum name)
		{
			const GLubyte* value = mGl.GetString(name);
			return std::string((nullptr != value) ? reinterpret_cast<const char*>(value) : "?");
		};
		mDescription = std::format("OpenGL {} ({}, {})", text(GL_VERSION), text(GL_RENDERER), text(GL_VENDOR));

		// The capabilities (docs/GRAPHICS_BACKENDS.md 2.1, 3.2): the context's version and the extensions queried
		GLint major = 3;
		GLint minor = 0;
		GLint flags = 0;
		GLint extensionCount = 0;
		if (nullptr != mGl.GetIntegerv)
		{
			mGl.GetIntegerv(GL_MAJOR_VERSION, &major);
			mGl.GetIntegerv(GL_MINOR_VERSION, &minor);
			mGl.GetIntegerv(GL_CONTEXT_FLAGS, &flags);
			mGl.GetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
		}
		bool khrDebug = false, bufferStorage = false, textureStorage = false, dsa = false, spirv = false, anisotropic = false;
		bool timerQuery = false, esBufferStorage = false, esBaseVertex = false;
		for (GLint i = 0; i < extensionCount && nullptr != mGl.GetStringi; ++i)
		{
			const GLubyte* name = mGl.GetStringi(GL_EXTENSIONS, GLuint(i));
			const std::string_view extension = (nullptr != name) ? reinterpret_cast<const char*>(name) : "";
			khrDebug = khrDebug || extension == "GL_KHR_debug";
			timerQuery = timerQuery || extension == "GL_EXT_disjoint_timer_query";
			esBufferStorage = esBufferStorage || extension == "GL_EXT_buffer_storage";
			esBaseVertex = esBaseVertex || extension == "GL_EXT_draw_elements_base_vertex" || extension == "GL_OES_draw_elements_base_vertex";
			bufferStorage = bufferStorage || extension == "GL_ARB_buffer_storage";
			textureStorage = textureStorage || extension == "GL_ARB_texture_storage";
			dsa = dsa || extension == "GL_ARB_direct_state_access";
			spirv = spirv || extension == "GL_ARB_gl_spirv";
			anisotropic = anisotropic || extension == "GL_ARB_texture_filter_anisotropic" || extension == "GL_EXT_texture_filter_anisotropic";
		}
		const auto atLeast = [&](GLint wantMajor, GLint wantMinor) { return !mEs && (major > wantMajor || (major == wantMajor && minor >= wantMinor)); };
		khrDebug = khrDebug || atLeast(4, 3);
		if (mEs)
		{
			// OpenGL ES (docs/android/OPENGLESGUIDESSAMSUNG.md 0.1: query, don't assume): KHR_debug is core in 3.2, else its
			// functions carry the KHR suffix; timer queries only with EXT_disjoint_timer_query (its EXT functions; ES 3.0
			// has no GL_TIME_ELAPSED). eglGetProcAddress may hand out a pointer for a name the driver lacks, so by extension
			const auto load = [](auto& function, const char* name) { function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(SDL_GL_GetProcAddress(name)); };
			const bool core32 = major > 3 || (major == 3 && minor >= 2);
			if (khrDebug && !core32)
			{
				load(mGl.DebugMessageCallback, "glDebugMessageCallbackKHR");
				load(mGl.PushDebugGroup, "glPushDebugGroupKHR");
				load(mGl.PopDebugGroup, "glPopDebugGroupKHR");
			}
			khrDebug = khrDebug || core32;
			// Buffer storage (EXT_buffer_storage: Adreno, Mali; the persistent ring, docs/android/OPENGLESGUIDESSAMSUNG.md 2:
			// no glBufferData per draw) and base-vertex draws (core in 3.2, else EXT / OES)
			mGl.BufferStorage = nullptr;
			if (esBufferStorage)
			{
				load(mGl.BufferStorage, "glBufferStorageEXT");
				bufferStorage = true;
			}
			if (!core32)
			{
				mGl.DrawElementsBaseVertex = nullptr;
				if (esBaseVertex)
					load(mGl.DrawElementsBaseVertex, "glDrawElementsBaseVertexEXT");
				if (esBaseVertex && nullptr == mGl.DrawElementsBaseVertex)
					load(mGl.DrawElementsBaseVertex, "glDrawElementsBaseVertexOES");
			}
			mGl.GetQueryObjectiv = nullptr;
			mGl.GetQueryObjectui64v = nullptr;
			if (timerQuery)
			{
				load(mGl.GetQueryObjectiv, "glGetQueryObjectivEXT");
				load(mGl.GetQueryObjectui64v, "glGetQueryObjectui64vEXT");
			}
		}
		// The 4.x paths (docs/GRAPHICS_BACKENDS.md 3.2, 3.3), each queried: buffer storage (4.4) for persistent mapping (the
		// desktop; ES with EXT_buffer_storage, above), immutable textures (4.2; core in ES 3.0); sync objects are 3.2 / ES 3.0 core
		bufferStorage = (bufferStorage || atLeast(4, 4)) && nullptr != mGl.BufferStorage && nullptr != mGl.MapBufferRange
			&& nullptr != mGl.FenceSync && nullptr != mGl.ClientWaitSync && nullptr != mGl.DeleteSync && nullptr != mGl.DrawElementsBaseVertex;
		mTextureStorage = (textureStorage || atLeast(4, 2) || mEs) && nullptr != mGl.TexStorage2D;
		// Anisotropic filtering (4.6, or the ARB / EXT extension; WebGL's EXT too): its highest
		mMaxAnisotropy = 1.0f;
		if ((anisotropic || atLeast(4, 6)) && nullptr != mGl.GetFloatv)
			mGl.GetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &mMaxAnisotropy);
		mDebugGroups = khrDebug && nullptr != mGl.PushDebugGroup && nullptr != mGl.PopDebugGroup;
		// The target's ways (docs/GRAPHICS_BACKENDS.md 3.2, 3.3): DSA (4.5) for the backend's textures (immutable storage),
		// SPIR-V (4.6) for its program; neither at the forced floor (bind-to-edit, GLSL 3.30)
		mDsa = (dsa || atLeast(4, 5)) && !isFloorForced() && nullptr != mGl.CreateTextures && nullptr != mGl.TextureParameteri
			&& nullptr != mGl.TextureStorage2D && nullptr != mGl.TextureSubImage2D && nullptr != mGl.BindTextureUnit;
		mSpirv = (spirv || atLeast(4, 6)) && !isFloorForced() && nullptr != mGl.ShaderBinary && nullptr != mGl.SpecializeShader;
		// The debug output where the context is a debug one: its messages logged as they come
		const bool debugOutput = khrDebug && (flags & GL_CONTEXT_FLAG_DEBUG_BIT) != 0 && nullptr != mGl.DebugMessageCallback;
		if (debugOutput)
		{
			mGl.Enable(GL_DEBUG_OUTPUT);
			mGl.Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
			mGl.DebugMessageCallback(logDebugMessage, nullptr);
		}
		BackendCaps caps;
		caps.mPersistentMapping = bufferStorage;
		caps.mTimelineSync = bufferStorage;			// (sync objects: what the persistent rings wait on)
		if (!buildProgram(&error))
		{
			HANAHANU_LOG_WARNING("{} backend: {}", getBackendName(mType), error);
			destroy();
			return false;
		}
		caps.mShaderModel = mSpirv ? 0x10 : mEs ? 0x30 : 0x33;		// SPIR-V 1.0 (OpenGL's) / GLSL 3.30 / ES 3.00
		// The tier: Mid with persistent mapping and immutable textures, Modern with DSA and SPIR-V too (GPU-driven draws
		// aren't written: the engines' renderers don't need them)
		caps.mTier = (caps.mPersistentMapping && mTextureStorage) ? ((mDsa && mSpirv) ? Tier::Modern : Tier::Mid) : Tier::Floor;
		caps.mApi = std::format("OpenGL{} {}.{} {}context; KHR_debug {}; texture storage {}; DSA {}; SPIR-V {}", mEs ? " ES" : "", major, minor,
			mEs ? "" : "core ", debugOutput ? "on (debug context)" : khrDebug ? "available" : "no", mTextureStorage ? "yes" : "no",
			mDsa ? "yes" : "no", mSpirv ? "yes" : "no");
		BackendCaps floor;
		floor.mShaderModel = caps.mShaderModel;
		setCaps(std::move(caps), std::move(floor));
		mGl.GenVertexArrays(1, &mVertexArray);
		if (mGl.hasTimerQueries())
			mGl.GenQueries(QUERY_COUNT, mQueries);
		setVSync(vsync);
		return true;
	}

	bool OpenGlBackend::buildProgram(std::string* outError)
	{
		GLuint vertex = 0;
		GLuint fragment = 0;
		if (mSpirv)
		{
			vertex = loadSpirv(mGl, GL_VERTEX_SHADER, SPIRV_OPENGL_QUAD_VERT, outError);
			fragment = (0 != vertex) ? loadSpirv(mGl, GL_FRAGMENT_SHADER, SPIRV_OPENGL_PRESENT_FRAG, outError) : 0;
			if (0 == fragment)
			{
				if (0 != vertex)
					mGl.DeleteShader(vertex);
				HANAHANU_LOG_WARNING("{} backend: the SPIR-V shaders failed, GLSL instead: {}", getBackendName(mType), *outError);
				mSpirv = false;
			}
		}
		if (!mSpirv)
		{
			const std::string header = mEs ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n";
			vertex = compileShader(mGl, GL_VERTEX_SHADER, header + VERTEX_SHADER, outError);
			if (0 == vertex)
				return false;
			fragment = compileShader(mGl, GL_FRAGMENT_SHADER, header + FRAGMENT_DECLARATIONS + PRESENT_RULES_GLSL + FRAGMENT_MAIN, outError);
			if (0 == fragment)
			{
				mGl.DeleteShader(vertex);
				return false;
			}
		}
		mProgram = mGl.CreateProgram();
		mGl.AttachShader(mProgram, vertex);
		mGl.AttachShader(mProgram, fragment);
		mGl.LinkProgram(mProgram);
		mGl.DeleteShader(vertex);
		mGl.DeleteShader(fragment);
		GLint status = 0;
		mGl.GetProgramiv(mProgram, GL_LINK_STATUS, &status);
		if (status == 0)
		{
			GLint length = 0;
			mGl.GetProgramiv(mProgram, GL_INFO_LOG_LENGTH, &length);
			std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
			mGl.GetProgramInfoLog(mProgram, length, nullptr, log.data());
			*outError = "shader program: " + log;
			return false;
		}
		mGl.UseProgram(mProgram);
		if (mSpirv)
		{
			// The locations and units opengl_present.frag gives them
			mSizeLocation = 0;
			mPixelArtLocation = 1;
			mOverlayOnLocation = 2;
			mShaderLocation = 3;
			return true;
		}
		mGl.Uniform1i(mGl.GetUniformLocation(mProgram, "uImage"), 0);
		mGl.Uniform1i(mGl.GetUniformLocation(mProgram, "uOverlay"), 1);
		mOverlayOnLocation = mGl.GetUniformLocation(mProgram, "uOverlayOn");
		mSizeLocation = mGl.GetUniformLocation(mProgram, "uSize");
		mPixelArtLocation = mGl.GetUniformLocation(mProgram, "uPixelArt");
		mShaderLocation = mGl.GetUniformLocation(mProgram, "uShader");
		return true;
	}

	void OpenGlBackend::destroy()
	{
		if (nullptr == mContext)
			return;
		SDL_GL_MakeCurrent(mWindow, static_cast<SDL_GLContext>(mContext));
		if (mImGui)
			stopImGui();
		destroyExtension();
		mGameTexture = 0;
		if (0 != mQueries[0])
			mGl.DeleteQueries(QUERY_COUNT, mQueries);
		for (int i = 0; i < QUERY_COUNT; ++i)
		{
			mQueries[i] = 0;
			mQueryPending[i] = false;
		}
		mQueryActive = -1;
		mGpuMs = -1.0;
		if (nullptr != mGl.DeleteTextures && 0 != mTexture)
			mGl.DeleteTextures(1, &mTexture);
		if (nullptr != mGl.DeleteTextures && 0 != mOverlay)
			mGl.DeleteTextures(1, &mOverlay);
		mOverlay = 0;
		mOverlayWidth = 0;
		mOverlayHeight = 0;
		mOverlayOn = false;
		if (nullptr != mGl.DeleteVertexArrays && 0 != mVertexArray)
			mGl.DeleteVertexArrays(1, &mVertexArray);
		if (nullptr != mGl.DeleteProgram && 0 != mProgram)
			mGl.DeleteProgram(mProgram);
		mTexture = 0;
		mTextureWidth = 0;
		mTextureHeight = 0;
		mVertexArray = 0;
		mProgram = 0;
		SDL_GL_DestroyContext(static_cast<SDL_GLContext>(mContext));		// with the dev textures
		mContext = nullptr;
		mWindow = nullptr;
		advanceGeneration();
	}

	bool OpenGlBackend::setVSync(bool enabled)
	{
		if (!SDL_GL_SetSwapInterval(enabled ? 1 : 0))
		{
			HANAHANU_LOG_WARNING("Can't set V-Sync: {}", SDL_GetError());
			return false;
		}
		return true;
	}

	void OpenGlBackend::getOutputSize(int& width, int& height) const
	{
		width = 0;
		height = 0;
		if (nullptr != mWindow)
			SDL_GetWindowSizeInPixels(mWindow, &width, &height);
	}

	GLuint OpenGlBackend::makeTexture(int width, int height, GLenum filter, bool alpha)
	{
		// DSA: made with its immutable storage, no binding; else bound to edit (the floor's way)
		GLuint texture = 0;
		if (mDsa)
			mGl.CreateTextures(GL_TEXTURE_2D, 1, &texture);
		else
		{
			mGl.GenTextures(1, &texture);
			mGl.BindTexture(GL_TEXTURE_2D, texture);
		}
		const auto parameter = [&](GLenum name, GLenum value)
		{
			if (mDsa)
				mGl.TextureParameteri(texture, name, static_cast<GLint>(value));
			else
				mGl.TexParameteri(GL_TEXTURE_2D, name, static_cast<GLint>(value));
		};
		parameter(GL_TEXTURE_MIN_FILTER, filter);
		parameter(GL_TEXTURE_MAG_FILTER, filter);
		parameter(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		parameter(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		// 0x00RRGGBB: bytes B, G, R, 0 on little-endian machines, 0, R, G, B on big-endian ones
		const bool little = (std::endian::native == std::endian::little);
		parameter(GL_TEXTURE_SWIZZLE_R, little ? GL_BLUE : GL_GREEN);
		parameter(GL_TEXTURE_SWIZZLE_G, little ? GL_GREEN : GL_BLUE);
		parameter(GL_TEXTURE_SWIZZLE_B, little ? GL_RED : GL_ALPHA);
		// (alpha: 0xAARRGGBB, the top byte the alpha)
		parameter(GL_TEXTURE_SWIZZLE_A, !alpha ? GL_ONE : little ? GL_ALPHA : GL_RED);
		if (mDsa)
			mGl.TextureStorage2D(texture, 1, GL_RGBA8, width, height);
		else
			mGl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		return texture;
	}

	void OpenGlBackend::writeTexture(GLuint texture, const Framebuffer& image)
	{
		mGl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
		if (mDsa)
			mGl.TextureSubImage2D(texture, 0, 0, 0, image.getWidth(), image.getHeight(), GL_RGBA, GL_UNSIGNED_BYTE, image.getPixels());
		else
		{
			mGl.BindTexture(GL_TEXTURE_2D, texture);
			mGl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.getWidth(), image.getHeight(), GL_RGBA, GL_UNSIGNED_BYTE, image.getPixels());
		}
	}

	void OpenGlBackend::bindTexture(GLuint unit, GLuint texture, GLint filter)
	{
		if (mDsa)
		{
			mGl.BindTextureUnit(unit, texture);
			if (0 != texture)
			{
				mGl.TextureParameteri(texture, GL_TEXTURE_MIN_FILTER, filter);
				mGl.TextureParameteri(texture, GL_TEXTURE_MAG_FILTER, filter);
			}
			return;
		}
		mGl.ActiveTexture(GL_TEXTURE0 + unit);
		mGl.BindTexture(GL_TEXTURE_2D, texture);
		if (0 != texture)
		{
			mGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
			mGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
		}
		mGl.ActiveTexture(GL_TEXTURE0);
	}

	void OpenGlBackend::upload(const Framebuffer& image)
	{
		if (nullptr == mContext || image.getWidth() <= 0 || image.getHeight() <= 0 || 0 != mGameTexture)
			return;				// (an extension's texture is the image instead)
		startTiming();
		if (image.getWidth() != mTextureWidth || image.getHeight() != mTextureHeight)
		{
			if (0 != mTexture)
				mGl.DeleteTextures(1, &mTexture);
			mTexture = makeTexture(image.getWidth(), image.getHeight(), GL_LINEAR, false);
			mTextureWidth = image.getWidth();
			mTextureHeight = image.getHeight();
		}
		writeTexture(mTexture, image);
	}

	void OpenGlBackend::drawGame(const Presentation& presentation)
	{
		startTiming();
		int outputWidth = 0;
		int outputHeight = 0;
		getOutputSize(outputWidth, outputHeight);
		mGl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		mGl.Disable(GL_SCISSOR_TEST);
		mGl.Disable(GL_BLEND);
		mGl.Disable(GL_DEPTH_TEST);
		mGl.Disable(GL_CULL_FACE);
		mGl.Viewport(0, 0, outputWidth, outputHeight);
		mGl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		mGl.Clear(GL_COLOR_BUFFER_BIT);
		const bool extension = (0 != mGameTexture);
		const GLuint source = extension ? mGameTexture : mTexture;
		const int sourceWidth = extension ? mGameWidth : mTextureWidth;
		const int sourceHeight = extension ? mGameHeight : mTextureHeight;
		if (0 == source)
			return;

		const Rect rect = computeGameRect(outputWidth, outputHeight, sourceWidth, sourceHeight, presentation);
		mGl.Viewport(static_cast<GLint>(rect.mX), static_cast<GLint>(outputHeight - rect.mY - rect.mHeight),
			static_cast<GLsizei>(rect.mWidth), static_cast<GLsizei>(rect.mHeight));
		mGl.UseProgram(mProgram);
		mGl.BindVertexArray(mVertexArray);
		const bool overlay = mOverlayOn;		// (sampled by uv: also over a larger image)
		mGl.Uniform1i(mOverlayOnLocation, overlay ? 1 : 0);
		const GLint filter = static_cast<GLint>((presentation.mFilter == FilterMode::Nearest) ? GL_NEAREST : GL_LINEAR);
		bindTexture(1, overlay ? mOverlay : 0, filter);
		bindTexture(0, source, filter);
		mGl.Uniform2f(mSizeLocation, static_cast<GLfloat>(sourceWidth), static_cast<GLfloat>(sourceHeight));
		mGl.Uniform1i(mPixelArtLocation, (presentation.mFilter == FilterMode::PixelArt) ? 1 : 0);
		mGl.Uniform1i(mShaderLocation, static_cast<GLint>(presentation.mShader));
		mGl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		mGl.BindVertexArray(0);
		mGl.Viewport(0, 0, outputWidth, outputHeight);
	}

	void OpenGlBackend::setGameTexture(GLuint texture, int width, int height)
	{
		mGameTexture = texture;
		mGameWidth = width;
		mGameHeight = height;
	}

	void OpenGlBackend::beginMarker(const char* name)
	{
		if (mDebugGroups)
			mGl.PushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, name);
	}

	void OpenGlBackend::endMarker()
	{
		if (mDebugGroups)
			mGl.PopDebugGroup();
	}

	void OpenGlBackend::startTiming()
	{
		if (0 == mQueries[0] || mQueryActive >= 0 || mQueryPending[mQueryNext])
			return;
		mQueryActive = mQueryNext;
		mQueryNext = (mQueryNext + 1) % QUERY_COUNT;
		mGl.BeginQuery(GL_TIME_ELAPSED, mQueries[mQueryActive]);
	}

	void OpenGlBackend::endTiming()
	{
		if (mQueryActive >= 0)
		{
			mGl.EndQuery(GL_TIME_ELAPSED);
			mQueryPending[mQueryActive] = true;
			mQueryActive = -1;
		}
		// ES's disjoint timer: a power or clock change while timing makes the results meaningless; dropped
		GLint disjoint = 0;
		if (mEs && 0 != mQueries[0])
			mGl.GetIntegerv(GL_GPU_DISJOINT, &disjoint);
		for (int i = 0; i < QUERY_COUNT; ++i)
		{
			if (!mQueryPending[i])
				continue;
			GLint available = 0;
			mGl.GetQueryObjectiv(mQueries[i], GL_QUERY_RESULT_AVAILABLE, &available);
			if (available == 0)
				continue;
			GLuint64 nanoseconds = 0;
			mGl.GetQueryObjectui64v(mQueries[i], GL_QUERY_RESULT, &nanoseconds);
			if (disjoint == 0)
				mGpuMs = double(nanoseconds) / 1e6;
			mQueryPending[i] = false;
		}
	}

	void OpenGlBackend::present()
	{
		endTiming();
		SDL_GL_SwapWindow(mWindow);
	}

	void OpenGlBackend::uploadOverlay(const Framebuffer* overlay)
	{
		mOverlayOn = false;
		if (nullptr == mContext || nullptr == overlay || overlay->getWidth() <= 0 || overlay->getHeight() <= 0)
			return;
		if (overlay->getWidth() != mOverlayWidth || overlay->getHeight() != mOverlayHeight)
		{
			if (0 != mOverlay)
				mGl.DeleteTextures(1, &mOverlay);
			mOverlay = makeTexture(overlay->getWidth(), overlay->getHeight(), GL_LINEAR, true);
			mOverlayWidth = overlay->getWidth();
			mOverlayHeight = overlay->getHeight();
		}
		writeTexture(mOverlay, *overlay);
		mOverlayOn = true;
	}

	bool OpenGlBackend::readOutput(Framebuffer& image)
	{
		int width = 0;
		int height = 0;
		getOutputSize(width, height);
		if (nullptr == mContext || width <= 0 || height <= 0)
			return false;
		std::vector<uint8> bytes(static_cast<size_t>(width) * height * 4);
		mGl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		mGl.PixelStorei(GL_PACK_ALIGNMENT, 4);
		mGl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, bytes.data());
		image.resize(width, height);
		for (int y = 0; y < height; ++y)
		{
			const uint8* row = bytes.data() + static_cast<size_t>(height - 1 - y) * width * 4;		// GL's rows go up
			uint32* out = image.getRow(y);
			for (int x = 0; x < width; ++x)
				out[x] = (uint32(row[x * 4]) << 16) | (uint32(row[x * 4 + 1]) << 8) | row[x * 4 + 2];
		}
		return mGl.GetError() == GL_NO_ERROR;
	}

	bool OpenGlBackend::startImGui()
	{
		if (!ImGui_ImplSDL3_InitForOpenGL(mWindow, mContext))
			return false;
		if (!ImGui_ImplOpenGL3_Init(mEs ? "#version 300 es" : "#version 330 core"))
		{
			ImGui_ImplSDL3_Shutdown();
			return false;
		}
		mImGui = true;
		return true;
	}

	void OpenGlBackend::stopImGui()
	{
		if (!mImGui)
			return;
		ImGui_ImplOpenGL3_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		mImGui = false;
	}

	void OpenGlBackend::newImGuiFrame()
	{
		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplSDL3_NewFrame();
	}

	void OpenGlBackend::renderImGui()
	{
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
	}

	uint64 OpenGlBackend::createTexture(int width, int height)
	{
		if (nullptr == mContext || width <= 0 || height <= 0)
			return 0;
		return makeTexture(width, height, GL_NEAREST, false);
	}

	bool OpenGlBackend::updateTexture(uint64 texture, const Framebuffer& image)
	{
		if (nullptr == mContext)
			return false;
		writeTexture(static_cast<GLuint>(texture), image);
		return true;
	}

	void OpenGlBackend::destroyTexture(uint64 texture)
	{
		if (nullptr == mContext)
			return;
		const GLuint name = static_cast<GLuint>(texture);
		mGl.DeleteTextures(1, &name);
	}

}
