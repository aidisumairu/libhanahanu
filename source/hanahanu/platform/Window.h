/*
*	The game window: the SDL window and its graphics backend (gpu/GpuBackend.h: software, opengl-software, opengl, vulkan), which
*	presents the framebuffer scaled to the window, V-Sync, fullscreen; the dev UI's ImGui renderer through the backend.
*
*	Scaling: Fit (largest size that fits, keeping the aspect), Integer (whole multiples of the vertical size), Stretch
*	(whole window). Aspect: Square pixels, 4:3 (the whole image as on a TV), or the NTSC pixel aspect of the mode
*	(32:35 for H40, 8:7 for H32). Filter: PixelArt (sharp edges with even pixel sizes at any scale), Nearest, Linear.
*	Screen shader (the GPU backends; gpu/shaders/present_rules.glsl): Scanlines, CRT (beams, aperture grille), Scale2x.
*
*	Backends: the one asked for, else the next of the fallback chain (vulkan -> opengl -> opengl-software -> software;
*	logged). setBackend() switches at run time; the SDL window is recreated when the backend needs other window flags
*	(SDL_WINDOW_OPENGL / SDL_WINDOW_VULKAN), at its place and size; the caller uploads its image again.
*
*	Phones and tablets (docs/android/SCREENGUIDE.md): landscape and reverse landscape only (SDL_HINT_ORIENTATIONS, unless
*	the engine set it first); fullscreen there is SDL's immersive mode, drawn into the cutouts; getSafeArea() is the part
*	clear of cutouts and gesture bars (re-read on SDL_EVENT_WINDOW_SAFE_AREA_CHANGED and resizes). setFrameRate() asks
*	Android's display for the engine's frame-rate cap (the surface's frame rate, API 30+), else a vsynced swap holds the
*	display's default (60 on many 120 / 144 Hz phones); elsewhere it does nothing.
*/

#pragma once

#include "hanahanu/core/Types.h"
#include "hanahanu/platform/gpu/GpuBackend.h"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

struct SDL_Window;
union SDL_Event;


namespace hanahanu
{
	class Framebuffer;
}

namespace hanahanu::platform
{

	enum class ScalingMode : uint8	{ Fit, Integer, Stretch };
	enum class AspectMode : uint8	{ Square, Tv, Ntsc };
	enum class FilterMode : uint8	{ PixelArt, Nearest, Linear };
	enum class ScreenShader : uint8	{ None, Scanlines, Crt, Scale2x };		// not on the software backend

	struct Presentation
	{
		ScalingMode mScaling = ScalingMode::Fit;
		AspectMode mAspect = AspectMode::Square;
		FilterMode mFilter = FilterMode::PixelArt;
		ScreenShader mShader = ScreenShader::None;
	};

	struct WindowConfig
	{
		std::string mTitle;
		int mWidth = 1280;
		int mHeight = 960;
		bool mFullscreen = false;
		bool mVSync = true;
		gpu::BackendType mBackend = gpu::BackendType::OpenGl;
		std::span<const uint8> mIconPng;			// the window's icon as a PNG (kept by the caller); empty: the system's
	};

	class Window
	{
	public:
		~Window()								{ destroy(); }

		bool create(const WindowConfig& config);		// SDL video, window and backend; false (logged) on failure
		void destroy();

		SDL_Window* getSdlWindow() const		{ return mWindow; }
		gpu::GpuBackend* getBackend() const		{ return mBackend.get(); }
		gpu::BackendType getBackendType() const;
		std::string getBackendDescription() const;
		// Switches the backend (with the fallback); false if none started (the window has no backend then)
		bool setBackend(gpu::BackendType type);
		// The engine's extension made for each backend that starts (gpu::BackendExtension; null from the factory: none),
		// and at once for the current backend
		using ExtensionFactory = std::function<std::unique_ptr<gpu::BackendExtension>(gpu::GpuBackend&)>;
		void setExtensionFactory(ExtensionFactory factory);

		// Returns true for events that change what the frame pacer needs to know (display, refresh rate)
		bool handleEvent(const SDL_Event& event);

		void setVSync(bool enabled);
		bool getVSync() const					{ return mVSync; }
		void setFullscreen(bool fullscreen);
		bool isFullscreen() const;
		void toggleFullscreen()					{ setFullscreen(!isFullscreen()); }
		double getDisplayRefreshRate() const;	// 0 if unknown
		float getContentScale() const;			// the display's UI scale (1.0 at 100 %; Android: pixels per dp)
		void getSafeArea(int& x, int& y, int& width, int& height) const;	// window coordinates; the whole window if none
		void setFrameRate(double framesPerSecond);	// 0: no preference
		void getWindowedSize(int& width, int& height) const;	// for the settings file

		void setPresentation(const Presentation& presentation)	{ mPresentation = presentation; }
		const Presentation& getPresentation() const		{ return mPresentation; }

		// Copies the framebuffer into the backend's game texture (resized when the framebuffer size changes)
		void upload(const Framebuffer& framebuffer);

		// Clears and draws the game image; then the dev UI draws over it; then present()
		void drawGame();
		void present();
		bool readOutput(Framebuffer& image);		// what's drawn before present() (gpu::GpuBackend::readOutput)

		void uploadOverlay(const Framebuffer* overlay)	{ if (nullptr != mBackend) mBackend->uploadOverlay(overlay); }
		double getGpuMs() const					{ return (nullptr != mBackend) ? mBackend->getGpuMs() : -1.0; }
		double getCpuWaitMs() const				{ return (nullptr != mBackend) ? mBackend->getCpuWaitMs() : -1.0; }
		bool getGpuMemory(uint64& usage, uint64& budget) const	{ return nullptr != mBackend && mBackend->getGpuMemory(usage, budget); }

		// Dear ImGui's platform and renderer backends (the ImGui context made by the caller); kept across setBackend
		bool startImGui();
		void stopImGui();
		void newImGuiFrame();
		void renderImGui();

	private:
		bool startBackend(gpu::BackendType requested);
		bool createSdlWindow(uint64 flags);
		void applyFrameRate();

	private:
		SDL_Window* mWindow = nullptr;
		uint64 mWindowFlags = 0;				// the backend's flags the window was made with
		std::unique_ptr<gpu::GpuBackend> mBackend;
		ExtensionFactory mExtensionFactory;
		std::string mTitle;
		std::span<const uint8> mIconPng;
		int mWindowedWidth = 0;					// size outside fullscreen, for the settings file
		int mWindowedHeight = 0;
		bool mStartFullscreen = false;
		Presentation mPresentation;
		bool mVSync = true;
		double mFrameRate = 0.0;
		void* mFrameRateSurface = nullptr;		// the Android surface the frame rate was set on (it changes on resume)
		bool mVideoStarted = false;
		bool mImGui = false;
	};

}
