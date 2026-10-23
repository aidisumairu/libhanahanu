/*
*	Developer mode (docs/dev-mode.md): Dear ImGui windows over the game, dev hotkeys, time control.
*
*	Exists only while dev mode is on (`-dev` / "DevMode" setting); in every build, off by default. D1 tools: overlay,
*	performance (frame times: percentiles, 1% lows, spikes, a graph split into PassParts, the frame rate cap, CSV), log console, time control, input (keys, mouse, gamepads), display settings, game panels.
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

#include <chrono>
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
		// The engine's frame rate cap (frames a second, 0 unlocked), shown and switched in the Performance window; none
		// without mFrameRates
		std::vector<int> mFrameRates;
		std::function<int()> mGetFrameRate;
		std::function<void(int)> mOnFrameRateRequested;
	};

	// Where a pass's time went, in milliseconds (what the engine measures; the rest of the interval is shown as "other")
	struct PassParts
	{
		double mEventsMs = 0.0;			// window events and input
		double mUpdateMs = 0.0;			// the game's update (its logic)
		double mRenderMs = 0.0;			// the game's drawing and the backend's presentation of it (CPU side)
		double mAudioMs = 0.0;			// mixing and queueing audio
		double mDevUiMs = 0.0;			// the dev UI itself
		double mPresentMs = 0.0;		// present, with its V-Sync / frame-latency wait
		double mCapMs = 0.0;			// the frame rate cap's wait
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
		// After the pass's present (and the frame rate cap's wait): its parts, for the pass recordPass recorded last.
		// Optional; a frame over 1.5 x the target logs a hitch line with its largest part
		void finishPass(const PassParts& parts);
		void resetStatistics();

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
		void drawFrameGraph(float width, float height);
		void updateStatistics();
		double targetMs() const;				// the cap's period, else the display's refresh with V-Sync; 0: none
		void saveFrameTimes();

	private:
		static const constexpr size_t HISTORY_SIZE = 4096;		// passes kept (68 s at 60 fps, 17 s at 240)
		static const constexpr size_t PART_COUNT = 7;			// PassParts' members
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
		struct Sample
		{
			float mPassMs = 0.0f;			// the interval since the previous pass
			float mGameMs = 0.0f;			// the game's time per frame
			float mGpuMs = -1.0f;
			float mParts[PART_COUNT] = {};	// PassParts, in its order
			uint64 mFrame = 0;
		};
		struct Statistics
		{
			size_t mCount = 0;				// samples summed up
			double mAverageFps = 0.0;
			double mLow1Fps = 0.0;			// the slowest 1% of frames' average, as frames a second
			double mLow01Fps = 0.0;
			double mP50 = 0.0, mP95 = 0.0, mP99 = 0.0, mMax = 0.0;		// frame times, ms
			double mJitterMs = 0.0;			// the frame times' standard deviation
			size_t mSpikes = 0;				// over 1.5 x the target
			size_t mMissed = 0;				// over the target by more than 10%
			std::vector<uint32> mHistogram;	// frame times in 1 ms bins (the last: 50 ms and over)
			double mMeanParts[PART_COUNT + 1] = {};		// ms per frame: PassParts', then the rest ("other")
		};
		std::vector<Sample> mSamples;		// a ring of HISTORY_SIZE
		size_t mHistoryPosition = 0;
		size_t mSampleCount = 0;			// valid samples (up to HISTORY_SIZE)
		Statistics mStats;
		double mStatsAge = 0.0;				// seconds since mStats was computed
		int mGraphPasses = 600;				// passes the frame graph shows
		bool mGraphParts = true;			// the graph's bars split into the parts
		std::filesystem::path mUserDataPath;
		std::string mSavedFrameTimes;		// the last export's file
		std::chrono::steady_clock::time_point mLastFinish;		// finishPass's previous call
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
