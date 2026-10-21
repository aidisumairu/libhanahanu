/*
*	The "software" backend: the engine's image presented with SDL_Renderer (SDL picks the driver: Direct3D 11 on Windows,
*	OpenGL / GLES or Vulkan elsewhere, its own software renderer as the last resort); the dev UI through ImGui's
*	SDL_Renderer backend. No screen shaders, no overlay, no extension; works without GPU drivers.
*/

#pragma once

#include "hanahanu/platform/gpu/GpuBackend.h"

struct SDL_Renderer;
struct SDL_Texture;


namespace hanahanu::platform::gpu
{

	class SoftwareBackend : public GpuBackend
	{
	public:
		~SoftwareBackend() override		{ destroy(); }

		BackendType getType() const override		{ return BackendType::Software; }
		std::string getDescription() const override;

		bool create(SDL_Window* window, bool vsync) override;
		void destroy() override;
		bool setVSync(bool enabled) override;
		void getOutputSize(int& width, int& height) const override;

		void upload(const Framebuffer& image) override;
		void drawGame(const Presentation& presentation) override;
		void present() override;
		bool readOutput(Framebuffer& image) override;

		bool startImGui() override;
		void stopImGui() override;
		void newImGuiFrame() override;
		void renderImGui() override;

		uint64 createTexture(int width, int height) override;
		bool updateTexture(uint64 texture, const Framebuffer& image) override;
		void destroyTexture(uint64 texture) override;

	private:
		SDL_Window* mWindow = nullptr;
		SDL_Renderer* mRenderer = nullptr;
		SDL_Texture* mTexture = nullptr;
		int mTextureWidth = 0;
		int mTextureHeight = 0;
		bool mImGui = false;
	};

}
