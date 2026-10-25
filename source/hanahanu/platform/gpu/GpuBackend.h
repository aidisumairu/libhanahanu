/*
*	The graphics backends: what presents the game's image in the window, draws the dev
*	UI (Dear ImGui's renderer backend for it) and makes the dev panels' textures.
*
*	  software          the engine's image presented with SDL_Renderer (works without GPU drivers)
*	  opengl-software   the engine's image presented with OpenGL 3.3 core / GLES 3.0 (no engine drawing on the GPU)
*	  opengl            OpenGL 3.3 core / GLES 3.0
*	  vulkan            Vulkan 1.1
*
*	The Window owns the SDL window and one backend; a backend that can't start falls back along vulkan -> opengl ->
*	opengl-software -> software (Window::create, setBackend). An engine draws its own way on a backend through an
*	extension (BackendExtension: Hanatoka's 3D renderer, Hanuka's frame renderer), which the window asks for on each
*	backend that starts (Window::setExtensionFactory; the factory decides by the backend's type, so the software ones get
*	none) and which reaches the backend's device through the concrete backend (e.g. OpenGlBackend::getGl,
*	setGameTexture; VulkanBackend's "For an engine's extension" part).
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

struct SDL_Window;


namespace hanahanu
{
	class Framebuffer;
}

namespace hanahanu::platform
{
	struct Presentation;
}

namespace hanahanu::platform::gpu
{

	enum class BackendType : uint8 { Software, OpenGlSoftware, OpenGl, Vulkan, Direct3D11, Direct3D12 };
	inline constexpr int BACKEND_COUNT = 6;

	const char* getBackendName(BackendType type);			// "software", "opengl-software", "opengl", "vulkan", "d3d11", "d3d12"
	std::optional<BackendType> findBackend(std::string_view name);
	uint64 getWindowFlags(BackendType type);				// SDL_WINDOW_OPENGL / SDL_WINDOW_VULKAN / 0
	std::optional<BackendType> getFallback(BackendType type);	// the next one to try, none after software

	// Where the game's image goes in an output of that size (the presentation's scaling and aspect), in pixels from the
	// top-left corner
	struct Rect
	{
		float mX = 0.0f;
		float mY = 0.0f;
		float mWidth = 0.0f;
		float mHeight = 0.0f;
	};
	Rect computeGameRect(int outputWidth, int outputHeight, int imageWidth, int imageHeight, const Presentation& presentation);

	// Changes with each backend destroyed: a texture made by a backend of an older generation is gone
	uint32 getGeneration();

	// What a backend's device can do (docs/GRAPHICS_BACKENDS.md 2.1): queried once when it starts, from real queries (never
	// guessed from a version), with the tier derived from them; code picks its path from these, never from version checks
	// of its own. Logged at the start. HANAHANU_FORCE_FLOOR in the environment caps every backend to its floor (the tier
	// and the optional features off) so the floor paths are run and tested
	enum class Tier : uint8 { Floor, Mid, Modern, Cutting };
	struct BackendCaps
	{
		Tier mTier = Tier::Floor;
		std::string mApi = "not queried yet";	// what was found, e.g. "feature level 11_1, ID3D11Device5, DXGI 1.6"
		bool mForcedFloor = false;				// HANAHANU_FORCE_FLOOR capped it
		// Feature bits (each from a query; false where a backend has no such thing or doesn't use it yet)
		bool mComputeShaders = false;
		bool mTimelineSync = false;				// timeline semaphores / D3D12 fences / D3D11.3 fences / GL sync objects
		bool mPersistentMapping = false;
		bool mBindless = false;
		bool mEnhancedBarriers = false;			// D3D12 enhanced barriers / Vulkan synchronization2
		bool mDynamicRendering = false;
		bool mTearing = false;					// presenting without V-Sync may tear (DXGI ALLOW_TEARING; Vulkan IMMEDIATE)
		bool mConstantBufferOffsets = false;	// D3D11.1 *SetConstantBuffers1 with offsets, dynamic constant buffers mapped without overwrite
		bool mRootSignature11 = false;			// D3D12 root signature 1.1
		uint32 mShaderModel = 0;				// D3D: 0x50 for 5.0, 0x60 for 6.0 …; Vulkan / GL: the SPIR-V / GLSL version used
		uint32 mResourceBindingTier = 0;		// D3D12
	};
	const char* getTierName(Tier tier);
	std::string describeCaps(const BackendCaps& caps);		// one line for the log
	bool isFloorForced();									// HANAHANU_FORCE_FLOOR set

	// An engine's own drawing on a backend; destroyed with the backend, before its device goes
	class BackendExtension
	{
	public:
		virtual ~BackendExtension() = default;
	};

	class GpuBackend
	{
	public:
		virtual ~GpuBackend() = default;

		virtual BackendType getType() const = 0;
		virtual std::string getDescription() const = 0;		// e.g. "OpenGL 4.6 (NVIDIA GeForce ...)"

		// Called before the window is created with getWindowFlags(type) (e.g. the GL context attributes)
		virtual void prepareWindow() {}
		virtual bool create(SDL_Window* window, bool vsync) = 0;		// false (logged) if it can't start
		virtual void destroy() = 0;

		virtual bool setVSync(bool enabled) = 0;
		virtual void getOutputSize(int& width, int& height) const = 0;

		// The game's image: uploaded when it changed; drawGame clears and draws it, then the dev UI, then present
		virtual void upload(const Framebuffer& image) = 0;
		virtual void drawGame(const Presentation& presentation) = 0;
		virtual void present() = 0;
		// What was drawn since drawGame (before present), as 0x00RRGGBB at the output's size (checks, -windowshot)
		virtual bool readOutput(Framebuffer& image) = 0;

		// The engine's extension on this backend (Window::setExtensionFactory); null if none
		BackendExtension* getExtension() const							{ return mExtension.get(); }
		void setExtension(std::unique_ptr<BackendExtension> extension)	{ mExtension = std::move(extension); }

		// What the device can do (BackendCaps; a backend that queries nothing yet reports its floor)
		const BackendCaps& getCaps() const							{ return mCaps; }

		// Drawn over the game's image at its size (alpha in the top byte; on-screen messages); null: none
		virtual void uploadOverlay(const Framebuffer* overlay)			{ (void)overlay; }

		// The GPU's time for a recent pass (uploads, frame pass, presentation, dev UI) in milliseconds; -1: not measured
		// (dev mode's Performance window)
		virtual double getGpuMs() const									{ return -1.0; }
		// The CPU's waits for the GPU (fences) in the last present, in milliseconds; -1: not measured (the waits are the
		// driver's own)
		virtual double getCpuWaitMs() const								{ return -1.0; }
		// The device-local memory in use and the budget the OS gives this process, in bytes (docs/GRAPHICS_BACKENDS.md
		// 5.4, 6.4: D3D12MA's budget, VMA's with VK_EXT_memory_budget); false: not known
		virtual bool getGpuMemory(uint64& usage, uint64& budget) const	{ (void)usage; (void)budget; return false; }
		// Over that budget at the last present (checkBudget; logged when it goes over and back under): an engine's
		// extension can free what it keeps cached
		bool isOverBudget() const										{ return mOverBudget; }

		// Debug markers (docs/GRAPHICS_BACKENDS.md 2.5) around the work recorded until the matching endMarker, for RenderDoc,
		// PIX and the drivers' tools: GL debug groups (4.3 / KHR_debug), D3D11 annotations, D3D12 command-list events, Vulkan
		// debug-utils labels (VK_EXT_debug_utils); nothing where there are none. Within a pass (the backend's own; an engine's
		// extension's, once it has started recording): ScopedMarker
		virtual void beginMarker(const char* name)						{ (void)name; }
		virtual void endMarker()										{}

		// Dear ImGui (the SDL3 platform backend and this backend's renderer backend); the ImGui context exists
		virtual bool startImGui() = 0;
		virtual void stopImGui() = 0;
		virtual void newImGuiFrame() = 0;
		virtual void renderImGui() = 0;

		// Dev panel images (nearest filtering), as ImGui texture ids; 0 if it can't
		virtual uint64 createTexture(int width, int height) = 0;
		virtual bool updateTexture(uint64 texture, const Framebuffer& image) = 0;
		virtual void destroyTexture(uint64 texture) = 0;

	protected:
		void destroyExtension()											{ mExtension.reset(); }	// first in destroy()
		// The backend's create(): its queries' results with the tier derived, and what its floor has (the API's version
		// matrix floor: e.g. D3D12's fences); with HANAHANU_FORCE_FLOOR, the floor's
		void setCaps(BackendCaps caps, BackendCaps floor);
		// The backend's present(), after its allocator's budget was refreshed: the budget's crossings logged, isOverBudget
		void checkBudget();
		BackendCaps mCaps;

	private:
		std::unique_ptr<BackendExtension> mExtension;
		bool mOverBudget = false;
	};

	// A debug marker for a scope: GpuBackend::beginMarker now, endMarker at its end
	class ScopedMarker
	{
	public:
		ScopedMarker(GpuBackend& backend, const char* name) : mBackend(backend)	{ mBackend.beginMarker(name); }
		~ScopedMarker()													{ mBackend.endMarker(); }
		ScopedMarker(const ScopedMarker&) = delete;
		ScopedMarker& operator=(const ScopedMarker&) = delete;

	private:
		GpuBackend& mBackend;
	};

	// The backend's object (not started); null for a backend this build doesn't have (the Direct3D ones off Windows)
	std::unique_ptr<GpuBackend> createBackend(BackendType type);

	// For the backends' destroy(): a new generation
	void advanceGeneration();

}
