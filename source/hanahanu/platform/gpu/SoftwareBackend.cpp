/*
*	The "software" backend (see SoftwareBackend.h).
*/

#include "hanahanu/platform/gpu/SoftwareBackend.h"
#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <format>


namespace hanahanu::platform::gpu
{

	std::string SoftwareBackend::getDescription() const
	{
		return std::format("SDL_Renderer ({})", (nullptr != mRenderer) ? SDL_GetRendererName(mRenderer) : "none");
	}

	bool SoftwareBackend::create(SDL_Window* window, bool vsync)
	{
		mWindow = window;
		mRenderer = SDL_CreateRenderer(window, nullptr);
		if (nullptr == mRenderer)
		{
			HANAHANU_LOG_WARNING("software backend: can't create the SDL renderer: {}", SDL_GetError());
			return false;
		}
		setVSync(vsync);
		return true;
	}

	void SoftwareBackend::destroy()
	{
		if (mImGui)
			stopImGui();
		if (nullptr != mTexture)
		{
			SDL_DestroyTexture(mTexture);
			mTexture = nullptr;
			mTextureWidth = 0;
			mTextureHeight = 0;
		}
		if (nullptr != mRenderer)
		{
			SDL_DestroyRenderer(mRenderer);		// with the dev textures
			mRenderer = nullptr;
			advanceGeneration();
		}
		mWindow = nullptr;
	}

	bool SoftwareBackend::setVSync(bool enabled)
	{
		if (nullptr != mRenderer && !SDL_SetRenderVSync(mRenderer, enabled ? 1 : SDL_RENDERER_VSYNC_DISABLED))
		{
			HANAHANU_LOG_WARNING("Can't set V-Sync: {}", SDL_GetError());
			return false;
		}
		return true;
	}

	void SoftwareBackend::getOutputSize(int& width, int& height) const
	{
		width = 0;
		height = 0;
		if (nullptr != mRenderer)
			SDL_GetCurrentRenderOutputSize(mRenderer, &width, &height);
	}

	void SoftwareBackend::upload(const Framebuffer& image)
	{
		if (nullptr == mRenderer || image.getWidth() <= 0 || image.getHeight() <= 0)
			return;
		if (image.getWidth() != mTextureWidth || image.getHeight() != mTextureHeight)
		{
			if (nullptr != mTexture)
				SDL_DestroyTexture(mTexture);
			mTexture = SDL_CreateTexture(mRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, image.getWidth(), image.getHeight());
			if (nullptr == mTexture)
			{
				HANAHANU_LOG_ERROR("Can't create the game texture: {}", SDL_GetError());
				mTextureWidth = 0;
				mTextureHeight = 0;
				return;
			}
			mTextureWidth = image.getWidth();
			mTextureHeight = image.getHeight();
		}
		SDL_UpdateTexture(mTexture, nullptr, image.getPixels(), image.getWidth() * 4);
	}

	void SoftwareBackend::drawGame(const Presentation& presentation)
	{
		SDL_SetRenderDrawColor(mRenderer, 0, 0, 0, 255);
		SDL_RenderClear(mRenderer);
		if (nullptr == mTexture)
			return;
		SDL_ScaleMode mode = SDL_SCALEMODE_PIXELART;
		switch (presentation.mFilter)
		{
			case FilterMode::PixelArt:	mode = SDL_SCALEMODE_PIXELART; break;
			case FilterMode::Nearest:	mode = SDL_SCALEMODE_NEAREST; break;
			case FilterMode::Linear:	mode = SDL_SCALEMODE_LINEAR; break;
		}
		SDL_SetTextureScaleMode(mTexture, mode);
		int outputWidth = 0;
		int outputHeight = 0;
		getOutputSize(outputWidth, outputHeight);
		const Rect rect = computeGameRect(outputWidth, outputHeight, mTextureWidth, mTextureHeight, presentation);
		const SDL_FRect target { rect.mX, rect.mY, rect.mWidth, rect.mHeight };
		SDL_RenderTexture(mRenderer, mTexture, nullptr, &target);
	}

	void SoftwareBackend::present()
	{
		SDL_RenderPresent(mRenderer);
	}

	bool SoftwareBackend::readOutput(Framebuffer& image)
	{
		SDL_Surface* read = SDL_RenderReadPixels(mRenderer, nullptr);
		if (nullptr == read)
			return false;
		SDL_Surface* surface = SDL_ConvertSurface(read, SDL_PIXELFORMAT_XRGB8888);
		SDL_DestroySurface(read);
		if (nullptr == surface)
			return false;
		image.resize(surface->w, surface->h);
		for (int y = 0; y < surface->h; ++y)
		{
			const uint32* row = reinterpret_cast<const uint32*>(static_cast<const uint8*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch);
			uint32* out = image.getRow(y);
			for (int x = 0; x < surface->w; ++x)
				out[x] = row[x] & 0xFFFFFF;
		}
		SDL_DestroySurface(surface);
		return true;
	}

	bool SoftwareBackend::startImGui()
	{
		if (!ImGui_ImplSDL3_InitForSDLRenderer(mWindow, mRenderer))
			return false;
		if (!ImGui_ImplSDLRenderer3_Init(mRenderer))
		{
			ImGui_ImplSDL3_Shutdown();
			return false;
		}
		mImGui = true;
		return true;
	}

	void SoftwareBackend::stopImGui()
	{
		if (!mImGui)
			return;
		ImGui_ImplSDLRenderer3_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		mImGui = false;
	}

	void SoftwareBackend::newImGuiFrame()
	{
		ImGui_ImplSDLRenderer3_NewFrame();
		ImGui_ImplSDL3_NewFrame();
	}

	void SoftwareBackend::renderImGui()
	{
		ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), mRenderer);
	}

	uint64 SoftwareBackend::createTexture(int width, int height)
	{
		if (nullptr == mRenderer)
			return 0;
		SDL_Texture* texture = SDL_CreateTexture(mRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
		if (nullptr == texture)
			return 0;
		SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
		return reinterpret_cast<uintptr_t>(texture);
	}

	bool SoftwareBackend::updateTexture(uint64 texture, const Framebuffer& image)
	{
		return SDL_UpdateTexture(reinterpret_cast<SDL_Texture*>(static_cast<uintptr_t>(texture)), nullptr, image.getPixels(), image.getWidth() * 4);
	}

	void SoftwareBackend::destroyTexture(uint64 texture)
	{
		SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(static_cast<uintptr_t>(texture)));
	}

}
