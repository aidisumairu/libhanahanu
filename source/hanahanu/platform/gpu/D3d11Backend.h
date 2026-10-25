/*
*	The "d3d11" backend (Direct3D 11; Windows only), following docs/GRAPHICS_BACKENDS.md 4: feature level 11_0 the floor,
*	11_1 and the newest interfaces where present (BackendCaps, logged); the same design as the opengl backend. A flip-model
*	swap chain on the window's HWND (tearing without V-Sync where allowed, a frame-latency waitable object); the game's image (0x00RRGGBB: B8G8R8X8) uploaded to a texture
*	and drawn with the presentation shader (D3dCommon.h, shaders/present_rules.hlsl), the overlay (B8G8R8A8) over it;
*	the dev UI through ImGui's DX11 backend, the dev panels' textures as shader resource views (ImGui's texture ids).
*	An engine's extension draws with the device and the immediate context (getDevice, getContext) and presents its own
*	texture instead of the uploaded image (setGameTexture).
*/

#pragma once

#include "hanahanu/platform/gpu/GpuBackend.h"

#include <d3d11sdklayers.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <array>
#include <unordered_set>


namespace hanahanu::platform::gpu
{

	class D3d11Backend : public GpuBackend
	{
	public:
		~D3d11Backend() override		{ destroy(); }

		BackendType getType() const override		{ return BackendType::Direct3D11; }
		std::string getDescription() const override		{ return mDescription; }

		bool create(SDL_Window* window, bool vsync) override;
		void destroy() override;
		bool setVSync(bool enabled) override;
		void getOutputSize(int& width, int& height) const override;

		void upload(const Framebuffer& image) override;
		void drawGame(const Presentation& presentation) override;
		void present() override;
		bool readOutput(Framebuffer& image) override;

		void uploadOverlay(const Framebuffer* overlay) override;
		double getGpuMs() const override				{ return mGpuMs; }
		double getCpuWaitMs() const override			{ return mCpuWaitMs; }
		void beginMarker(const char* name) override;
		void endMarker() override;

		bool startImGui() override;
		void stopImGui() override;
		void newImGuiFrame() override;
		void renderImGui() override;

		uint64 createTexture(int width, int height) override;
		bool updateTexture(uint64 texture, const Framebuffer& image) override;
		void destroyTexture(uint64 texture) override;

	public:
		// For an engine's extension: the device, its immediate context (the backend sets every state it uses in
		// drawGame), a texture of its own presented as the game's image (null: the uploaded image again; kept referenced
		// until replaced), the GPU time counted from its first work (startTiming)
		ID3D11Device* getDevice() const					{ return mDevice.Get(); }
		ID3D11DeviceContext* getContext() const			{ return mContext.Get(); }
		void setGameTexture(ID3D11ShaderResourceView* texture, int width, int height);
		void startTiming();

	private:
		struct Texture
		{
			Microsoft::WRL::ComPtr<ID3D11Texture2D> mTexture;
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> mView;
			int mWidth = 0;
			int mHeight = 0;
		};
		bool makeTexture(Texture& texture, int width, int height, DXGI_FORMAT format);
		bool updateTarget();			// the swap chain's buffers at the window's size, their render target view
		void endTiming();

	private:
		SDL_Window* mWindow = nullptr;
		Microsoft::WRL::ComPtr<ID3D11Device> mDevice;
		Microsoft::WRL::ComPtr<ID3D11DeviceContext> mContext;
		Microsoft::WRL::ComPtr<ID3D11InfoQueue> mInfoQueue;		// the debug layer's messages (HANAHANU_D3D_DEBUG)
		Microsoft::WRL::ComPtr<ID3DUserDefinedAnnotation> mAnnotation;	// the markers (Direct3D 11.1's)
		Microsoft::WRL::ComPtr<IDXGISwapChain1> mSwapChain;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> mTarget;
		int mTargetWidth = 0;
		int mTargetHeight = 0;
		UINT mSwapFlags = 0;				// the swap chain's (ResizeBuffers takes them again)
		void* mFrameLatency = nullptr;		// HANDLE: the swap chain's frame-latency waitable object
		bool mVSync = true;
		std::string mDescription;

		Microsoft::WRL::ComPtr<ID3D11VertexShader> mVertexShader;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> mPixelShader;
		Microsoft::WRL::ComPtr<ID3D11Buffer> mConstants;
		Microsoft::WRL::ComPtr<ID3D11SamplerState> mNearest;
		Microsoft::WRL::ComPtr<ID3D11SamplerState> mLinear;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> mRasterizer;

		Texture mImage;
		Texture mOverlay;
		bool mOverlayOn = false;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> mGameTexture;	// setGameTexture's
		int mGameWidth = 0;
		int mGameHeight = 0;
		bool mImGui = false;
		std::unordered_set<ID3D11ShaderResourceView*> mDevTextures;		// createTexture's (one reference each)

		// GPU time: a disjoint query with two timestamps per present, read when done
		struct Timing
		{
			Microsoft::WRL::ComPtr<ID3D11Query> mDisjoint, mStart, mEnd;
			bool mPending = false;
		};
		static constexpr int QUERY_COUNT = 4;
		std::array<Timing, QUERY_COUNT> mTimings;
		int mTimingNext = 0;
		int mTimingActive = -1;
		double mGpuMs = -1.0;
		double mCpuWaitMs = -1.0;
	};

}
