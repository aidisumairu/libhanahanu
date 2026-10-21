/*
*	Developer mode (docs/dev-mode.md): Dear ImGui windows over the game, dev hotkeys, time control.
*
*	Exists only while dev mode is on (`-dev` / "DevMode" setting); in every build, off by default. D1 tools: overlay,
*	performance, log console, time control, input (keys, mouse, gamepads), display settings, game panels.
*
*	Hotkeys (dev mode only; ignored while an ImGui text field has the keyboard):
*		F1				dev windows on / off
*		F2				overlay on / off
*		F9				pause / resume
*		F10				step one frame (pauses)
*		Tab (hold)		fast forward (x4)
*		Backspace (hold) slow motion (x0.25)
*	Always (Application): F11 / Alt+Enter fullscreen.
*/

#pragma once

#include "hanahanu/core/Framebuffer.h"
#include "hanahanu/platform/ImageTexture.h"
#include "hanahanu/platform/Input.h"
#include "hanahanu/platform/gpu/GpuBackend.h"

#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

union SDL_Event;

namespace hanahanu::platform
{
	class AudioOutput;
	class Input;
	class Window;
}


namespace hanahanu::dev
{

	struct TimeControl
	{
		bool mPaused = false;
		int mStepFrames = 0;			// frames to run while paused (F10, the Step button)
		float mSpeed = 1.0f;			// set in the Time window
		bool mFastForward = false;		// Tab held
		bool mSlowMotion = false;		// Backspace held

		double getSpeed() const		{ return mFastForward ? 4.0 : mSlowMotion ? 0.25 : mSpeed; }
	};

	// What the dev windows look at and change; owned by the Application
	struct DevContext
	{
		platform::Window* mWindow = nullptr;
		platform::Input* mInput = nullptr;
		platform::AudioOutput* mAudio = nullptr;		// null without audio
		std::function<void()> mOnDisplayChanged;		// V-Sync changed
		std::function<void(platform::gpu::BackendType)> mOnRendererRequested;	// the Display panel's renderer choice
		// The engine's own lines at the end of these windows (ImGui calls; Hanuka: its frame pacer, its pads)
		std::function<void()> mDrawOverlay;
		std::function<void()> mDrawPerformance;
		std::function<void()> mDrawInput;
		std::function<void()> mDrawDisplay;
	};

	class DevMode
	{
	public:
		bool initialize(const DevContext& context, const std::filesystem::path& userDataPath);
		void shutdown();

		// Feeds ImGui; returns true if a dev hotkey used the event
		bool processEvent(const SDL_Event& event);
		bool wantsKeyboard() const;		// the game ignores the keyboard while true

		TimeControl& getTimeControl()		{ return mTime; }
		platform::Window* getWindow() const	{ return mContext.mWindow; }		// e.g. for platform::ImageTexture

		// Per pass of the main loop: wall time since the previous pass, game frames run, the game's time for them
		void recordPass(double passSeconds, int framesRun, double gameSeconds, uint64 frameNumber);

		// Builds the dev UI for this pass and draws it (after the game image, before present)
		void draw();

		// Game panels: a window per panel, listed in the "Game" menu
		void addPanel(std::string name, std::function<void()> drawContents);
		bool isPanelShown(std::string_view name) const;		// open, with the dev windows shown

		// Opens dev windows and game panels by name ("Performance,Log"; -devopen=); panels registered
		// later open when they appear
		void openWindows(const std::string& names);

	private:
		struct Panel
		{
			std::string mName;
			std::function<void()> mDraw;
			bool mOpen = false;
		};

		struct LogLine
		{
			uint8 mLevel = 0;
			std::string mText;
		};

		void drawMenuBar();
		void drawOverlay();
		void drawPerformanceWindow();
		void drawLogWindow();
		void drawTimeWindow();
		void drawInputWindow();
		void drawDisplayWindow();

	private:
		static const constexpr size_t HISTORY_SIZE = 240;
		static const constexpr size_t LOG_LINES = 2000;

		DevContext mContext;
		bool mInitialized = false;
		std::string mIniPath;			// ImGui keeps the pointer
		int mLogListenerId = 0;

		bool mShowWindows = true;		// F1
		bool mShowOverlay = true;		// F2
		bool mShowPerformance = false;
		bool mShowLog = true;
		bool mShowTime = false;
		bool mShowInput = false;
		bool mShowDisplay = false;
		std::vector<std::string> mToOpen;		// openWindows' names not found yet
		bool mShowImGuiDemo = false;

		TimeControl mTime;
		std::vector<Panel> mPanels;

		// Statistics
		std::vector<float> mPassMs;			// ring buffers of HISTORY_SIZE
		std::vector<float> mGameMs;
		size_t mHistoryPosition = 0;
		double mRateWindowSeconds = 0.0;
		int mRateWindowFrames = 0;
		int mRateWindowPasses = 0;
		double mGameFps = 0.0;
		double mPresentFps = 0.0;
		uint64 mFrameNumber = 0;

		// Log console (filled from any thread)
		std::mutex mLogMutex;
		std::deque<LogLine> mLogLines;
		bool mLogScrollToBottom = true;
		int mLogMinLevel = 0;
		char mLogFilter[128] = {};
	};

}
