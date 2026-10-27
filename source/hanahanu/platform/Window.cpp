/*
*	The game window (see Window.h).
*/

#include "hanahanu/platform/Window.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

#if defined(SDL_PLATFORM_ANDROID)
#include <android/native_window.h>
#include <dlfcn.h>
#endif


namespace hanahanu::platform
{

	bool Window::create(const WindowConfig& config)
	{
		SDL_SetHintWithPriority(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight", SDL_HINT_DEFAULT);	// (the engine's own wins)
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
		{
			HANAHANU_LOG_ERROR("SDL video subsystem: {}", SDL_GetError());
			return false;
		}
		mVideoStarted = true;
		mTitle = config.mTitle;
		mIconPng = config.mIconPng;
		mWindowedWidth = config.mWidth;
		mWindowedHeight = config.mHeight;
		mStartFullscreen = config.mFullscreen;
		mVSync = config.mVSync;
		if (!startBackend(config.mBackend))
		{
			HANAHANU_LOG_ERROR("No graphics backend could start");
			destroy();
			return false;
		}
		HANAHANU_LOG_INFO("Window: display refresh {:.3f} Hz, content scale {:.2f}", getDisplayRefreshRate(), getContentScale());
		return true;
	}

	bool Window::createSdlWindow(uint64 flags)
	{
		int x = SDL_WINDOWPOS_CENTERED;
		int y = SDL_WINDOWPOS_CENTERED;
		bool fullscreen = mStartFullscreen;
		if (nullptr != mWindow)
		{
			SDL_GetWindowPosition(mWindow, &x, &y);
			fullscreen = isFullscreen();
			SDL_DestroyWindow(mWindow);
			mWindow = nullptr;
		}
		SDL_WindowFlags windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | static_cast<SDL_WindowFlags>(flags);
		if (fullscreen)
			windowFlags |= SDL_WINDOW_FULLSCREEN;
		mWindow = SDL_CreateWindow(mTitle.c_str(), mWindowedWidth, mWindowedHeight, windowFlags);
		if (nullptr == mWindow)
		{
			HANAHANU_LOG_WARNING("Can't create the window: {}", SDL_GetError());
			return false;
		}
		SDL_SetWindowPosition(mWindow, x, y);
		SDL_SetWindowMinimumSize(mWindow, 320, 224);
		if (!mIconPng.empty())
		{
			if (SDL_Surface* icon = SDL_LoadPNG_IO(SDL_IOFromConstMem(mIconPng.data(), mIconPng.size()), true))
			{
				SDL_SetWindowIcon(mWindow, icon);
				SDL_DestroySurface(icon);
			}
			else
				HANAHANU_LOG_WARNING("Can't read the window's icon: {}", SDL_GetError());
		}
		mWindowFlags = flags;
		return true;
	}

	bool Window::startBackend(gpu::BackendType requested)
	{
		for (std::optional<gpu::BackendType> type = requested; type.has_value(); type = gpu::getFallback(*type))
		{
			std::unique_ptr<gpu::GpuBackend> backend = gpu::createBackend(*type);
			if (nullptr == backend)
			{
				HANAHANU_LOG_WARNING("Graphics backend {}: not in this build yet", gpu::getBackendName(*type));
				continue;
			}
			backend->prepareWindow();
			const uint64 flags = gpu::getWindowFlags(*type);
			if ((nullptr == mWindow || flags != mWindowFlags) && !createSdlWindow(flags))
				continue;
			if (backend->create(mWindow, mVSync))
			{
				mBackend = std::move(backend);
				if (mExtensionFactory)
					mBackend->setExtension(mExtensionFactory(*mBackend));
				if (*type != requested)
					HANAHANU_LOG_WARNING("Graphics backend {} instead of {}", gpu::getBackendName(*type), gpu::getBackendName(requested));
				HANAHANU_LOG_INFO("Graphics backend: {}, {}", gpu::getBackendName(*type), mBackend->getDescription());
				HANAHANU_LOG_INFO("Graphics backend {} caps: {}", gpu::getBackendName(*type), gpu::describeCaps(mBackend->getCaps()));
				return true;
			}
		}
		return false;
	}

	bool Window::setBackend(gpu::BackendType type)
	{
		if (nullptr == mWindow)
			return false;
		const bool imgui = mImGui;
		if (imgui)
			stopImGui();
		if (nullptr != mBackend)
		{
			mBackend->destroy();
			mBackend.reset();
		}
		const bool started = startBackend(type);
		if (started && imgui)
			startImGui();
		return started;
	}

	void Window::setExtensionFactory(ExtensionFactory factory)
	{
		mExtensionFactory = std::move(factory);
		if (nullptr != mBackend)
			mBackend->setExtension(mExtensionFactory ? mExtensionFactory(*mBackend) : nullptr);
	}

	void Window::destroy()
	{
		if (mImGui)
			stopImGui();
		if (nullptr != mBackend)
		{
			mBackend->destroy();
			mBackend.reset();
		}
		if (nullptr != mWindow)
		{
			SDL_DestroyWindow(mWindow);
			mWindow = nullptr;
		}
		if (mVideoStarted)
		{
			SDL_QuitSubSystem(SDL_INIT_VIDEO);
			mVideoStarted = false;
		}
	}

	gpu::BackendType Window::getBackendType() const
	{
		return (nullptr != mBackend) ? mBackend->getType() : gpu::BackendType::OpenGl;
	}

	std::string Window::getBackendDescription() const
	{
		return (nullptr != mBackend) ? mBackend->getDescription() : std::string("none");
	}

	bool Window::handleEvent(const SDL_Event& event)
	{
		if (nullptr == mWindow)
			return false;
		const bool ours = (event.window.windowID == SDL_GetWindowID(mWindow));		// not a window recreated since
		switch (event.type)
		{
			case SDL_EVENT_WINDOW_RESIZED:
				if (ours && !isFullscreen() && !(SDL_GetWindowFlags(mWindow) & SDL_WINDOW_MAXIMIZED))
				{
					mWindowedWidth = event.window.data1;
					mWindowedHeight = event.window.data2;
				}
				return false;

			case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
			case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
			case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
				return ours;

			case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
				return true;

			default:
				return false;
		}
	}

	void Window::setVSync(bool enabled)
	{
		mVSync = enabled;
		if (nullptr != mBackend)
			mBackend->setVSync(enabled);
	}

	void Window::setFullscreen(bool fullscreen)
	{
		if (nullptr != mWindow)
			SDL_SetWindowFullscreen(mWindow, fullscreen);		// borderless at the desktop mode
	}

	bool Window::isFullscreen() const
	{
		return (nullptr != mWindow) && (SDL_GetWindowFlags(mWindow) & SDL_WINDOW_FULLSCREEN) != 0;
	}

	double Window::getDisplayRefreshRate() const
	{
		if (nullptr == mWindow)
			return 0.0;
		const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(mWindow));
		if (nullptr == mode)
			return 0.0;
		if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0)
			return static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator;
		return mode->refresh_rate;
	}

	float Window::getContentScale() const
	{
		if (nullptr == mWindow)
			return 1.0f;
		const float scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(mWindow));
		return (scale > 0.0f) ? scale : 1.0f;
	}

	void Window::getSafeArea(int& x, int& y, int& width, int& height) const
	{
		SDL_Rect area = {};
		if (nullptr == mWindow || !SDL_GetWindowSafeArea(mWindow, &area) || area.w <= 0 || area.h <= 0)
		{
			area.x = area.y = 0;
			if (nullptr != mWindow)
				SDL_GetWindowSize(mWindow, &area.w, &area.h);
		}
		x = area.x;
		y = area.y;
		width = area.w;
		height = area.h;
	}

	void Window::setFrameRate(double framesPerSecond)
	{
		mFrameRate = std::max(framesPerSecond, 0.0);
		mFrameRateSurface = nullptr;
		applyFrameRate();
	}

	void Window::applyFrameRate()
	{
#if defined(SDL_PLATFORM_ANDROID)
		if (nullptr == mWindow)
			return;
		void* surface = SDL_GetPointerProperty(SDL_GetWindowProperties(mWindow), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
		if (nullptr == surface || surface == mFrameRateSurface)
			return;
		mFrameRateSurface = surface;
		// API 30 / 31 (looked up: the APK runs from API 26); "always": the player's cap may need a mode switch that isn't seamless
		using SetFrameRate = int32_t (*)(ANativeWindow*, float, int8_t);
		using SetFrameRateWithStrategy = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
		// (in libandroid.so: RTLD_DEFAULT searches only the app's own global libraries, which it isn't one of)
		static void* const android = dlopen("libandroid.so", RTLD_NOW);
		static const auto withStrategy = reinterpret_cast<SetFrameRateWithStrategy>((nullptr != android) ? dlsym(android, "ANativeWindow_setFrameRateWithChangeStrategy") : nullptr);
		static const auto plain = reinterpret_cast<SetFrameRate>((nullptr != android) ? dlsym(android, "ANativeWindow_setFrameRate") : nullptr);
		constexpr int8_t COMPATIBILITY_DEFAULT = 0, CHANGE_ALWAYS = 1;
		ANativeWindow* window = static_cast<ANativeWindow*>(surface);
		const float rate = float(mFrameRate);
		const int32_t result = (nullptr != withStrategy) ? withStrategy(window, rate, COMPATIBILITY_DEFAULT, CHANGE_ALWAYS)
			: (nullptr != plain) ? plain(window, rate, COMPATIBILITY_DEFAULT) : 1;
		if (result == 1)
			HANAHANU_LOG_INFO("Window: the display's frame rate can't be asked for (Android before 11)");
		else if (result != 0)
			HANAHANU_LOG_WARNING("Window: asking the display for {:.0f} fps failed ({})", mFrameRate, result);
		else
			HANAHANU_LOG_INFO("Window: asked the display for {:.0f} fps", mFrameRate);
#endif
	}

	void Window::getWindowedSize(int& width, int& height) const
	{
		width = mWindowedWidth;
		height = mWindowedHeight;
	}

	void Window::upload(const Framebuffer& framebuffer)
	{
		if (nullptr != mBackend)
			mBackend->upload(framebuffer);
	}

	void Window::drawGame()
	{
		if (nullptr != mBackend)
			mBackend->drawGame(mPresentation);
	}

	void Window::present()
	{
		if (nullptr != mBackend)
			mBackend->present();
		applyFrameRate();		// (Android: again on a new surface, after a resume)
	}

	bool Window::readOutput(Framebuffer& image)
	{
		return (nullptr != mBackend) && mBackend->readOutput(image);
	}

	bool Window::startImGui()
	{
		mImGui = (nullptr != mBackend) && mBackend->startImGui();
		return mImGui;
	}

	void Window::stopImGui()
	{
		if (mImGui && nullptr != mBackend)
			mBackend->stopImGui();
		mImGui = false;
	}

	void Window::newImGuiFrame()
	{
		if (mImGui)
			mBackend->newImGuiFrame();
	}

	void Window::renderImGui()
	{
		if (mImGui)
			mBackend->renderImGui();
	}

}
