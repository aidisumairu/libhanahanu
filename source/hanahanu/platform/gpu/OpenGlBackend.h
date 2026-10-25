/*
*	The OpenGL backends (OpenGL 3.3 core; OpenGL ES 3.0 on Android), opengl and opengl-software: the same backend, an
*	engine's extension (its GPU drawing) only on opengl (the engine's factory decides by the type). Through our own
*	declarations (GlFunctions.h): the
*	game's image uploaded as a texture and drawn with our shader (the presentation's scaling and aspect, the filters, the
*	screen shaders of shaders/present_rules.glsl), an overlay over it at its size.
*	The dev UI through ImGui's OpenGL 3 backend; the dev panels' textures as GL textures.
*
*	The image's pixels (0x00RRGGBB in memory order) are uploaded as bytes; the texture's swizzle puts the channels in
*	place (and alpha at one), on little- and big-endian machines alike.
*/

#pragma once

#include "hanahanu/platform/gpu/GlFunctions.h"
#include "hanahanu/platform/gpu/GpuBackend.h"


namespace hanahanu::platform::gpu
{

	class OpenGlBackend : public GpuBackend
	{
	public:
		explicit OpenGlBackend(BackendType type) : mType(type) {}
		~OpenGlBackend() override		{ destroy(); }

		BackendType getType() const override		{ return mType; }
		std::string getDescription() const override		{ return mDescription; }

		void prepareWindow() override;
		bool create(SDL_Window* window, bool vsync) override;
		void destroy() override;
		bool setVSync(bool enabled) override;
		void getOutputSize(int& width, int& height) const override;

		void upload(const Framebuffer& image) override;
		void drawGame(const Presentation& presentation) override;
		void present() override;
		bool readOutput(Framebuffer& image) override;

		// For an engine's extension: the context's functions, OpenGL ES or not, and a texture of its own presented as
		// the game's image instead of the uploaded one (0: the uploaded image again)
		GlFunctions& getGl()							{ return mGl; }
		bool isEs() const								{ return mEs; }
		// Immutable textures (glTexStorage2D: 4.2 / ARB_texture_storage, ES 3.0), off with HANAHANU_FORCE_FLOOR; persistent
		// mapping: getCaps().mPersistentMapping
		bool hasTextureStorage() const					{ return mTextureStorage && !mCaps.mForcedFloor; }
		// GL_TEXTURE_MAX_ANISOTROPY's highest (4.6 / ARB_ or EXT_texture_filter_anisotropic), 1 without
		float getMaxAnisotropy() const					{ return mMaxAnisotropy; }
		void setGameTexture(GLuint texture, int width, int height);
		void startTiming();						// at the pass's first GPU work (the GPU time per present)
		void uploadOverlay(const Framebuffer* overlay) override;
		double getGpuMs() const override				{ return mGpuMs; }
		void beginMarker(const char* name) override;
		void endMarker() override;

		bool startImGui() override;
		void stopImGui() override;
		void newImGuiFrame() override;
		void renderImGui() override;

		uint64 createTexture(int width, int height) override;
		bool updateTexture(uint64 texture, const Framebuffer& image) override;
		void destroyTexture(uint64 texture) override;

	private:
		GLuint makeTexture(int width, int height, GLenum filter, bool alpha);
		void writeTexture(GLuint texture, const Framebuffer& image);		// the whole texture from the image
		void bindTexture(GLuint unit, GLuint texture, GLint filter);		// on that unit, with that filter
		void endTiming();					// at present; then the finished queries read
		bool buildProgram(std::string* outError);

	private:
		BackendType mType;
		SDL_Window* mWindow = nullptr;
		void* mContext = nullptr;				// SDL_GLContext
		GlFunctions mGl;
		bool mEs = false;						// OpenGL ES (Android)
		bool mDebugGroups = false;				// KHR_debug's groups (the markers)
		bool mTextureStorage = false;			// hasTextureStorage's query
		float mMaxAnisotropy = 1.0f;
		bool mDsa = false;						// direct state access (4.5 / ARB_direct_state_access) for the textures
		bool mSpirv = false;					// the program from SPIR-V (4.6 / ARB_gl_spirv); GLSL if it fails
		std::string mDescription;
		GLuint mProgram = 0;
		GLint mSizeLocation = -1;
		GLint mPixelArtLocation = -1;
		GLint mShaderLocation = -1;
		GLuint mVertexArray = 0;
		GLuint mTexture = 0;
		int mTextureWidth = 0;
		int mTextureHeight = 0;
		GLuint mOverlay = 0;
		int mOverlayWidth = 0;
		int mOverlayHeight = 0;
		bool mOverlayOn = false;
		GLint mOverlayOnLocation = -1;
		bool mImGui = false;
		GLuint mGameTexture = 0;				// setGameTexture's (not owned)
		int mGameWidth = 0;
		int mGameHeight = 0;

		// GPU time: timer queries (GL_TIME_ELAPSED), one per pass, read when done
		static constexpr int QUERY_COUNT = 4;
		GLuint mQueries[QUERY_COUNT] = {};
		bool mQueryPending[QUERY_COUNT] = {};
		int mQueryNext = 0;
		int mQueryActive = -1;
		double mGpuMs = -1.0;
	};

}
