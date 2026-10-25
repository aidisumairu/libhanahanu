/*
*	Developer mode (see DevMode.h).
*/

#include "hanahanu/dev/DevMode.h"
#include "hanahanu/core/Log.h"
#include "hanahanu/platform/AudioOutput.h"
#include "hanahanu/platform/Input.h"
#include "hanahanu/platform/Platform.h"
#include "hanahanu/platform/Window.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <numeric>


namespace hanahanu::dev
{

	namespace
	{
		constexpr double STATS_SECONDS = 10.0;			// the statistics' span
		constexpr size_t HISTOGRAM_BINS = 51;			// 1 ms each; the last 50 ms and over
		// PassParts' members, then "other" (the interval's rest)
		constexpr const char* PART_NAMES[] = { "events", "update", "render", "audio", "dev UI", "present", "cap", "other" };
		constexpr ImU32 PART_COLORS[] = { IM_COL32(120, 140, 170, 255), IM_COL32(80, 150, 240, 255), IM_COL32(90, 200, 110, 255),
			IM_COL32(180, 120, 220, 255), IM_COL32(110, 110, 110, 255), IM_COL32(240, 160, 60, 255), IM_COL32(60, 90, 90, 255),
			IM_COL32(200, 200, 200, 255) };

		ImVec4 getLevelColor(uint8 level)
		{
			switch (static_cast<log::Level>(level))
			{
				case log::Level::Trace:		return ImVec4(0.55f, 0.55f, 0.55f, 1.0f);
				case log::Level::Debug:		return ImVec4(0.70f, 0.75f, 0.80f, 1.0f);
				case log::Level::Info:		return ImVec4(0.92f, 0.92f, 0.92f, 1.0f);
				case log::Level::Warning:	return ImVec4(1.00f, 0.80f, 0.30f, 1.0f);
				case log::Level::Error:		return ImVec4(1.00f, 0.40f, 0.35f, 1.0f);
			}
			return ImVec4(1, 1, 1, 1);
		}

	}


	bool DevMode::initialize(const DevContext& context, const std::filesystem::path& userDataPath)
	{
		mContext = context;
		mSamples.assign(HISTORY_SIZE, Sample());
		mUserDataPath = userDataPath;

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		ImGuiIO& io = ImGui::GetIO();
		io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
		mIniPath = platform::pathToUtf8(userDataPath / "imgui.ini");
		io.IniFilename = mIniPath.c_str();

		ImGui::StyleColorsDark();
		const float scale = mContext.mWindow->getContentScale();
		ImGuiStyle& style = ImGui::GetStyle();
		style.ScaleAllSizes(scale);
		style.FontScaleDpi = scale;

		if (!mContext.mWindow->startImGui())
		{
			HANAHANU_LOG_ERROR("Dev mode: ImGui start-up failed");
			ImGui::DestroyContext();
			return false;
		}

		mLogListenerId = log::addListener([this](log::Level level, std::string_view message)
		{
			std::lock_guard lock(mLogMutex);
			mLogLines.push_back(LogLine { static_cast<uint8>(level), std::string(message) });
			while (mLogLines.size() > LOG_LINES)
				mLogLines.pop_front();
		});

		mInitialized = true;
		HANAHANU_LOG_INFO("Dev mode: Dear ImGui {}; F1 windows, F2 overlay, F9 pause, F10 step, Tab fast forward, Backspace slow motion", ImGui::GetVersion());
		return true;
	}

	void DevMode::shutdown()
	{
		if (!mInitialized)
			return;
		log::removeListener(mLogListenerId);
		mContext.mWindow->stopImGui();
		ImGui::DestroyContext();
		mInitialized = false;
	}

	bool DevMode::processEvent(const SDL_Event& event)
	{
		if (!mInitialized)
			return false;
		ImGui_ImplSDL3_ProcessEvent(&event);

		const bool isKeyDown = (event.type == SDL_EVENT_KEY_DOWN);
		const bool isKeyUp = (event.type == SDL_EVENT_KEY_UP);
		if (!isKeyDown && !isKeyUp)
			return false;

		// Holds: released even while ImGui has the keyboard
		const SDL_Scancode scancode = event.key.scancode;
		if (scancode == SDL_SCANCODE_TAB || scancode == SDL_SCANCODE_BACKSPACE)
		{
			const bool held = isKeyDown && !wantsKeyboard();
			if (scancode == SDL_SCANCODE_TAB)
				mTime.mFastForward = held;
			else
				mTime.mSlowMotion = held;
			return true;
		}

		if (!isKeyDown || event.key.repeat || wantsKeyboard())
			return false;
		switch (scancode)
		{
			case SDL_SCANCODE_F1:	mShowWindows = !mShowWindows; return true;
			case SDL_SCANCODE_F2:	mShowOverlay = !mShowOverlay; return true;
			case SDL_SCANCODE_F9:	mTime.mPaused = !mTime.mPaused; return true;
			case SDL_SCANCODE_F10:	mTime.mPaused = true; ++mTime.mStepFrames; return true;
			default:				return false;
		}
	}

	bool DevMode::wantsKeyboard() const
	{
		if (!mInitialized)
			return false;
		const ImGuiIO& io = ImGui::GetIO();
		return io.WantCaptureKeyboard || io.WantTextInput;
	}

	void DevMode::recordPass(double passSeconds, int framesRun, double gameSeconds, uint64 frameNumber)
	{
		mFrameNumber = frameNumber;
		Sample& sample = mSamples[mHistoryPosition];
		sample = Sample();
		sample.mPassMs = static_cast<float>(passSeconds * 1000.0);
		sample.mGameMs = (framesRun > 0) ? static_cast<float>(gameSeconds * 1000.0 / framesRun) : 0.0f;
		sample.mGpuMs = (nullptr != mContext.mWindow) ? static_cast<float>(mContext.mWindow->getGpuMs()) : -1.0f;
		sample.mFrame = frameNumber;
		mHistoryPosition = (mHistoryPosition + 1) % HISTORY_SIZE;
		mSampleCount = std::min(mSampleCount + 1, HISTORY_SIZE);

		mRateWindowSeconds += passSeconds;
		mRateWindowFrames += framesRun;
		++mRateWindowPasses;
		if (mRateWindowSeconds >= 0.5)
		{
			mGameFps = mRateWindowFrames / mRateWindowSeconds;
			mPresentFps = mRateWindowPasses / mRateWindowSeconds;
			mRateWindowSeconds = 0.0;
			mRateWindowFrames = 0;
			mRateWindowPasses = 0;
		}
		mStatsAge += passSeconds;
		if (mStatsAge >= 0.5)
			updateStatistics();
	}

	void DevMode::finishPass(const PassParts& parts)
	{
		if (mSampleCount == 0)
			return;
		// The pass's length measured here, from the previous finishPass: exactly the loop's turn the parts are of (the
		// interval recordPass got runs from one pass's start to the next, which straddles two turns)
		const auto now = std::chrono::steady_clock::now();
		Sample& sample = mSamples[(mHistoryPosition + HISTORY_SIZE - 1) % HISTORY_SIZE];
		if (mLastFinish.time_since_epoch().count() != 0)
			sample.mPassMs = static_cast<float>(std::chrono::duration<double, std::milli>(now - mLastFinish).count());
		mLastFinish = now;
		const double values[PART_COUNT] = { parts.mEventsMs, parts.mUpdateMs, parts.mRenderMs, parts.mAudioMs, parts.mDevUiMs,
			parts.mPresentMs, parts.mCapMs };
		for (size_t i = 0; i < PART_COUNT; ++i)
			sample.mParts[i] = static_cast<float>(values[i]);

		// A hitch: logged with its largest part (not while paused, nor in the first two seconds' loading)
		const double target = targetMs();
		if (target > 0.0 && sample.mPassMs > 1.5 * target && !mTime.mPaused && mFrameNumber > 120)
		{
			double other = sample.mPassMs;
			size_t largest = 0;
			for (size_t i = 0; i < PART_COUNT; ++i)
			{
				other -= sample.mParts[i];
				if (sample.mParts[i] > sample.mParts[largest])
					largest = i;
			}
			const bool otherLargest = other > sample.mParts[largest];
			HANAHANU_LOG_INFO("dev: hitch at frame {}: {:.1f} ms (target {:.1f}); the largest part {} {:.1f} ms", sample.mFrame,
				sample.mPassMs, target, otherLargest ? "other" : PART_NAMES[largest], otherLargest ? other : double(sample.mParts[largest]));
		}
	}

	void DevMode::resetStatistics()
	{
		std::fill(mSamples.begin(), mSamples.end(), Sample());
		mHistoryPosition = 0;
		mSampleCount = 0;
		mStats = Statistics();
		mStatsAge = 0.0;
	}

	double DevMode::targetMs() const
	{
		// The cap's period; with V-Sync the display's refresh is a floor under it
		const int rate = mContext.mGetFrameRate ? mContext.mGetFrameRate() : 0;
		double target = (rate > 0) ? 1000.0 / rate : 0.0;
		if (nullptr != mContext.mWindow && mContext.mWindow->getVSync())
		{
			const double refresh = mContext.mWindow->getDisplayRefreshRate();
			if (refresh > 0.0)
				target = std::max(target, 1000.0 / refresh);
		}
		return target;
	}

	void DevMode::updateStatistics()
	{
		// Over the last STATS_SECONDS of passes
		mStatsAge = 0.0;
		Statistics stats;
		stats.mHistogram.assign(HISTOGRAM_BINS, 0);
		std::vector<float> times;
		double sum = 0.0;
		double parts[PART_COUNT + 1] = {};
		for (size_t i = 0; i < mSampleCount && sum < STATS_SECONDS * 1000.0; ++i)
		{
			const Sample& sample = mSamples[(mHistoryPosition + HISTORY_SIZE - 1 - i) % HISTORY_SIZE];
			if (sample.mPassMs <= 0.0f)
				continue;
			times.push_back(sample.mPassMs);
			sum += sample.mPassMs;
			double known = 0.0;
			for (size_t p = 0; p < PART_COUNT; ++p)
			{
				parts[p] += sample.mParts[p];
				known += sample.mParts[p];
			}
			parts[PART_COUNT] += std::max(0.0, double(sample.mPassMs) - known);
		}
		stats.mCount = times.size();
		if (times.empty())
		{
			mStats = std::move(stats);
			return;
		}
		const double target = targetMs();
		double squares = 0.0;
		const double mean = sum / double(times.size());
		for (const float time : times)
		{
			squares += (time - mean) * (time - mean);
			stats.mSpikes += (target > 0.0 && time > 1.5 * target) ? 1 : 0;
			stats.mMissed += (target > 0.0 && time > 1.1 * target) ? 1 : 0;
			++stats.mHistogram[std::min(size_t(time), HISTOGRAM_BINS - 1)];
		}
		std::sort(times.begin(), times.end());
		const size_t n = times.size();
		const auto percentile = [&](double q) { return double(times[std::min(n - 1, size_t(q * double(n)))]); };
		// The slowest share's average frame time, as frames a second (the usual "1% low")
		const auto low = [&](size_t share) {
			const size_t count = std::max<size_t>(1, n / share);
			return 1000.0 * double(count) / std::accumulate(times.end() - std::ptrdiff_t(count), times.end(), 0.0);
		};
		stats.mAverageFps = 1000.0 / mean;
		stats.mLow1Fps = low(100);
		stats.mLow01Fps = low(1000);
		stats.mP50 = percentile(0.50);
		stats.mP95 = percentile(0.95);
		stats.mP99 = percentile(0.99);
		stats.mMax = times.back();
		stats.mJitterMs = std::sqrt(squares / double(n));
		for (size_t p = 0; p <= PART_COUNT; ++p)
			stats.mMeanParts[p] = parts[p] / double(n);
		mStats = std::move(stats);
	}

	void DevMode::saveFrameTimes()
	{
		// The whole history, oldest first, to the user data folder
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		const std::filesystem::path path = mUserDataPath / std::format("frametimes-{:%Y%m%d-%H%M%S}.csv", now);
		std::ofstream file(path);
		file << "frame,pass_ms,game_ms,gpu_ms";
		for (size_t p = 0; p < PART_COUNT; ++p)
			file << ',' << PART_NAMES[p] << "_ms";
		file << '\n';
		for (size_t i = mSampleCount; i-- > 0;)
		{
			const Sample& sample = mSamples[(mHistoryPosition + HISTORY_SIZE - 1 - i) % HISTORY_SIZE];
			file << sample.mFrame << ',' << sample.mPassMs << ',' << sample.mGameMs << ',' << sample.mGpuMs;
			for (const float part : sample.mParts)
				file << ',' << part;
			file << '\n';
		}
		mSavedFrameTimes = file ? platform::pathToUtf8(path) : "can't write " + platform::pathToUtf8(path);
		HANAHANU_LOG_INFO("dev: frame times saved: {}", mSavedFrameTimes);
	}

	void DevMode::addPanel(std::string name, std::function<void()> drawContents)
	{
		const auto pending = std::find(mToOpen.begin(), mToOpen.end(), name);
		const bool open = (pending != mToOpen.end());
		if (open)
			mToOpen.erase(pending);
		mPanels.push_back(Panel { std::move(name), std::move(drawContents), open });
	}

	bool DevMode::isPanelShown(std::string_view name) const
	{
		return mInitialized && mShowWindows
			&& std::any_of(mPanels.begin(), mPanels.end(), [name](const Panel& panel) { return panel.mOpen && panel.mName == name; });
	}

	void DevMode::openWindows(const std::string& names)
	{
		size_t start = 0;
		while (start <= names.size())
		{
			const size_t end = std::min(names.find(',', start), names.size());
			const std::string name = names.substr(start, end - start);
			start = end + 1;
			if (name.empty())
				continue;
			bool* const builtIn = (name == "Performance") ? &mShowPerformance : (name == "Log") ? &mShowLog : (name == "Time") ? &mShowTime
				: (name == "Input") ? &mShowInput : (name == "Display") ? &mShowDisplay : nullptr;
			if (nullptr != builtIn)
			{
				*builtIn = true;
				continue;
			}
			const auto panel = std::find_if(mPanels.begin(), mPanels.end(), [&name](const Panel& p) { return p.mName == name; });
			if (panel != mPanels.end())
				panel->mOpen = true;
			else
				mToOpen.push_back(name);
		}
	}

	void DevMode::draw()
	{
		if (!mInitialized)
			return;

		mContext.mWindow->newImGuiFrame();
		ImGui::NewFrame();

		if (mShowWindows)
		{
			ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
			drawMenuBar();
			if (mShowPerformance)	drawPerformanceWindow();
			if (mShowLog)			drawLogWindow();
			if (mShowTime)			drawTimeWindow();
			if (mShowInput)			drawInputWindow();
			if (mShowDisplay)		drawDisplayWindow();
			if (mShowImGuiDemo)		ImGui::ShowDemoWindow(&mShowImGuiDemo);
			for (size_t i = 0; i < mPanels.size(); ++i)
			{
				Panel& panel = mPanels[i];
				if (!panel.mOpen)
					continue;
				// First use: cascaded from the top left, so panels opened together don't hide each other
				const float step = 32.0f * ImGui::GetStyle().FontScaleDpi;
				const ImGuiViewport* viewport = ImGui::GetMainViewport();
				ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + step * float(i + 1), viewport->WorkPos.y + step * float(i + 1)), ImGuiCond_FirstUseEver);
				ImGui::SetNextWindowSize(ImVec2(520.0f * ImGui::GetStyle().FontScaleDpi, 480.0f * ImGui::GetStyle().FontScaleDpi), ImGuiCond_FirstUseEver);
				if (ImGui::Begin(panel.mName.c_str(), &panel.mOpen))
					panel.mDraw();
				ImGui::End();
			}
		}
		if (mShowOverlay)
			drawOverlay();

		ImGui::Render();
		mContext.mWindow->renderImGui();
	}

	void DevMode::drawMenuBar()
	{
		if (!ImGui::BeginMainMenuBar())
			return;
		if (ImGui::BeginMenu("Dev"))
		{
			ImGui::MenuItem("Overlay", "F2", &mShowOverlay);
			ImGui::MenuItem("Performance", nullptr, &mShowPerformance);
			ImGui::MenuItem("Log", nullptr, &mShowLog);
			ImGui::MenuItem("Time", nullptr, &mShowTime);
			ImGui::MenuItem("Input", nullptr, &mShowInput);
			ImGui::MenuItem("Display", nullptr, &mShowDisplay);
			ImGui::Separator();
			ImGui::MenuItem("ImGui demo", nullptr, &mShowImGuiDemo);
			ImGui::Separator();
			if (ImGui::MenuItem("Hide dev windows", "F1"))
				mShowWindows = false;
			ImGui::EndMenu();
		}
		if (!mPanels.empty() && ImGui::BeginMenu("Game"))
		{
			for (Panel& panel : mPanels)
				ImGui::MenuItem(panel.mName.c_str(), nullptr, &panel.mOpen);
			ImGui::EndMenu();
		}

		// Time state on the right side of the bar
		const std::string state = mTime.mPaused ? std::format("PAUSED  frame {}", mFrameNumber)
			: std::format("x{:.2f}  frame {}", mTime.getSpeed(), mFrameNumber);
		ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(state.c_str()).x - ImGui::GetStyle().ItemSpacing.x * 2.0f);
		ImGui::TextUnformatted(state.c_str());
		ImGui::EndMainMenuBar();
	}

	void DevMode::drawOverlay()
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float margin = 8.0f;
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - margin, viewport->WorkPos.y + margin), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
		ImGui::SetNextWindowBgAlpha(0.55f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings
			| ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoInputs;
		if (ImGui::Begin("##overlay", nullptr, flags))
		{
			// Frames a second against the target: white when even the 1% low holds it (98%), yellow while the average is
			// within 90%, else red
			const double target = targetMs();
			const double targetFps = (target > 0.0) ? 1000.0 / target : 0.0;
			const ImVec4 color = (targetFps <= 0.0 || mStats.mLow1Fps >= 0.98 * targetFps) ? ImVec4(0.92f, 0.92f, 0.92f, 1.0f)
				: (mStats.mAverageFps >= 0.9 * targetFps) ? ImVec4(1.0f, 0.8f, 0.3f, 1.0f) : ImVec4(1.0f, 0.4f, 0.35f, 1.0f);
			const std::string targetText = (targetFps > 0.0) ? std::format("target {:.0f}", targetFps) : std::string("no target");
			ImGui::TextColored(color, "%.1f fps  1%% low %.1f  (%s)", mStats.mAverageFps, mStats.mLow1Fps, targetText.c_str());
			ImGui::Text("frame %.2f ms  p99 %.2f  max %.2f", mStats.mP50, mStats.mP99, mStats.mMax);
			const Sample& last = mSamples[(mHistoryPosition + HISTORY_SIZE - 1) % HISTORY_SIZE];
			ImGui::Text("game %.2f ms/frame", last.mGameMs);
			if (nullptr != mContext.mWindow)
			{
				const double gpuMs = mContext.mWindow->getGpuMs();
				const std::string gpu = (gpuMs >= 0.0) ? std::format(" gpu {:.2f} ms", gpuMs) : std::string();
				ImGui::Text("%s%s, V-Sync %s", platform::gpu::getBackendName(mContext.mWindow->getBackendType()), gpu.c_str(),
					mContext.mWindow->getVSync() ? "on" : "off");
			}
			if (nullptr != mContext.mAudio && mContext.mAudio->isOpen())
				ImGui::Text("audio %.0f ms, rate x%.4f", mContext.mAudio->getQueuedMs(), mContext.mAudio->getRateRatio());
			if (mTime.mPaused)
				ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "PAUSED (F9)");
			else if (mTime.getSpeed() != 1.0)
				ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "speed x%.2f", mTime.getSpeed());
			if (mContext.mDrawOverlay)
				mContext.mDrawOverlay();
		}
		ImGui::End();
	}

	void DevMode::drawFrameGraph(float width, float height)
	{
		// The last mGraphPasses passes as bars, newest on the right: split into the parts (and "other": the rest of the
		// interval) or coloured by the target (green, yellow over 110%, red over 150%); the target as a line
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		ImGui::InvisibleButton("##frames", ImVec2(width, height));
		ImDrawList* const draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), IM_COL32(20, 20, 24, 255));
		const size_t count = std::min(size_t(mGraphPasses), mSampleCount);
		if (count == 0)
			return;
		const double target = targetMs();
		float top = static_cast<float>(std::max(target * 2.0, 5.0));
		for (size_t i = 0; i < count; ++i)
			top = std::max(top, mSamples[(mHistoryPosition + HISTORY_SIZE - 1 - i) % HISTORY_SIZE].mPassMs);
		top = std::min(top, std::max(static_cast<float>(target * 6.0), 100.0f));		// (a load's seconds don't flatten the rest)
		const float barWidth = width / float(mGraphPasses);
		const auto y = [&](float ms) { return origin.y + height - std::min(ms, top) / top * height; };
		for (size_t i = 0; i < count; ++i)
		{
			const Sample& sample = mSamples[(mHistoryPosition + HISTORY_SIZE - 1 - i) % HISTORY_SIZE];
			const float right = origin.x + width - float(i) * barWidth;
			const float left = right - std::max(barWidth, 1.0f);
			float known = 0.0f;
			for (const float part : sample.mParts)
				known += part;
			if (mGraphParts && known > 0.0f)
			{
				float base = 0.0f;
				for (size_t p = 0; p < PART_COUNT; ++p)
				{
					if (sample.mParts[p] > 0.0f)
						draw->AddRectFilled(ImVec2(left, y(base + sample.mParts[p])), ImVec2(right, y(base)), PART_COLORS[p]);
					base += sample.mParts[p];
				}
				if (sample.mPassMs > base)
					draw->AddRectFilled(ImVec2(left, y(sample.mPassMs)), ImVec2(right, y(base)), PART_COLORS[PART_COUNT]);
			}
			else
			{
				const ImU32 color = (target <= 0.0 || sample.mPassMs <= 1.1 * target) ? IM_COL32(90, 200, 110, 255)
					: (sample.mPassMs <= 1.5 * target) ? IM_COL32(230, 200, 70, 255) : IM_COL32(235, 85, 70, 255);
				draw->AddRectFilled(ImVec2(left, y(sample.mPassMs)), ImVec2(right, y(0.0f)), color);
			}
		}
		if (target > 0.0)
		{
			const float line = y(static_cast<float>(target));
			draw->AddLine(ImVec2(origin.x, line), ImVec2(origin.x + width, line), IM_COL32(255, 255, 255, 160));
			draw->AddText(ImVec2(origin.x + 4.0f, line - ImGui::GetFontSize()), IM_COL32(255, 255, 255, 200), std::format("{:.2f} ms", target).c_str());
		}
		draw->AddText(ImVec2(origin.x + 4.0f, origin.y + 2.0f), IM_COL32(200, 200, 200, 200), std::format("{:.1f} ms", top).c_str());

		// The pass under the mouse
		if (ImGui::IsItemHovered())
		{
			const size_t i = size_t((origin.x + width - ImGui::GetIO().MousePos.x) / barWidth);
			if (i < count)
			{
				const Sample& sample = mSamples[(mHistoryPosition + HISTORY_SIZE - 1 - i) % HISTORY_SIZE];
				ImGui::BeginTooltip();
				ImGui::Text("frame %llu: %.3f ms", static_cast<unsigned long long>(sample.mFrame), sample.mPassMs);
				float known = 0.0f;
				for (size_t p = 0; p < PART_COUNT; ++p)
				{
					known += sample.mParts[p];
					if (sample.mParts[p] > 0.0f)
						ImGui::Text("  %s %.3f ms", PART_NAMES[p], sample.mParts[p]);
				}
				if (known > 0.0f)
					ImGui::Text("  other %.3f ms", std::max(0.0f, sample.mPassMs - known));
				if (sample.mGpuMs >= 0.0f)
					ImGui::Text("gpu %.3f ms", sample.mGpuMs);
				ImGui::EndTooltip();
			}
		}
	}

	void DevMode::drawPerformanceWindow()
	{
		// First use: on the right, under the overlay (the Log window takes the left)
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 8.0f, viewport->WorkPos.y + 120.0f * scale), ImGuiCond_FirstUseEver, ImVec2(1.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(620.0f * scale, 470.0f * scale), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Performance", &mShowPerformance))
		{
			ImGui::End();
			return;
		}
		const float width = ImGui::GetContentRegionAvail().x;
		const double target = targetMs();

		// The summary, over the last STATS_SECONDS
		const std::string targetText = (target > 0.0) ? std::format("target {:.2f} fps, {:.2f} ms", 1000.0 / target, target)
			: std::string("no target: unlocked, V-Sync off");
		ImGui::Text("%.2f fps   1%% low %.2f   0.1%% low %.2f   (%s)", mStats.mAverageFps, mStats.mLow1Fps, mStats.mLow01Fps, targetText.c_str());
		ImGui::Text("Frame time  p50 %.2f   p95 %.2f   p99 %.2f   max %.2f ms   jitter %.2f ms", mStats.mP50, mStats.mP95, mStats.mP99,
			mStats.mMax, mStats.mJitterMs);
		if (target > 0.0)
			ImGui::Text("Over the target: %zu of %zu frames by > 10%%, %zu spikes (> 1.5 x)", mStats.mMissed, mStats.mCount, mStats.mSpikes);
		ImGui::TextDisabled("Over the last %.0f s (%zu frames); the game %.2f fps, %.2f presents/s", STATS_SECONDS, mStats.mCount, mGameFps, mPresentFps);

		// Controls: the cap, V-Sync, the statistics
		if (!mContext.mFrameRates.empty() && mContext.mGetFrameRate && mContext.mOnFrameRateRequested)
		{
			const int rate = mContext.mGetFrameRate();
			const auto name = [](int r) { return (r > 0) ? std::to_string(r) : std::string("unlocked"); };
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
			if (ImGui::BeginCombo("Frame rate", name(rate).c_str()))
			{
				for (const int choice : mContext.mFrameRates)
				{
					if (ImGui::Selectable(name(choice).c_str(), choice == rate))
						mContext.mOnFrameRateRequested(choice);
				}
				ImGui::EndCombo();
			}
			ImGui::SameLine();
		}
		if (nullptr != mContext.mWindow)
		{
			bool vsync = mContext.mWindow->getVSync();
			if (ImGui::Checkbox("V-Sync", &vsync))
			{
				mContext.mWindow->setVSync(vsync);
				if (mContext.mOnDisplayChanged)
					mContext.mOnDisplayChanged();
			}
			ImGui::SameLine();
		}
		if (ImGui::Button("Reset"))
			resetStatistics();
		ImGui::SameLine();
		if (ImGui::Button("Save frame times (CSV)"))
			saveFrameTimes();
		if (!mSavedFrameTimes.empty())
			ImGui::TextDisabled("%s", mSavedFrameTimes.c_str());

		// The frame graph and its legend: the parts' mean over the statistics' frames
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
		ImGui::SliderInt("Frames shown", &mGraphPasses, 60, int(HISTORY_SIZE), "%d", ImGuiSliderFlags_Logarithmic);
		ImGui::SameLine();
		ImGui::Checkbox("Parts", &mGraphParts);
		drawFrameGraph(width, ImGui::GetFontSize() * 9.0f);
		for (size_t p = 0; p <= PART_COUNT; ++p)
		{
			if (p > 0)
				ImGui::SameLine();
			ImGui::ColorButton(PART_NAMES[p], ImGui::ColorConvertU32ToFloat4(PART_COLORS[p]), ImGuiColorEditFlags_NoTooltip,
				ImVec2(ImGui::GetFontSize() * 0.8f, ImGui::GetFontSize() * 0.8f));
			ImGui::SameLine();
			ImGui::Text("%s %.2f", PART_NAMES[p], mStats.mMeanParts[p]);
		}
		ImGui::TextDisabled("Mean ms per frame; hover the graph for one frame's parts");

		// The frame times' distribution
		if (!mStats.mHistogram.empty())
		{
			std::vector<float> bins(mStats.mHistogram.size());
			std::transform(mStats.mHistogram.begin(), mStats.mHistogram.end(), bins.begin(), [](uint32 n) { return float(n); });
			ImGui::PlotHistogram("##histogram", bins.data(), int(bins.size()), 0, "frame times, 1 ms bins (0 ... 50+ ms)", 0.0f, FLT_MAX,
				ImVec2(width, ImGui::GetFontSize() * 4.0f));
		}

		if (nullptr != mContext.mWindow)
		{
			const double gpuMs = mContext.mWindow->getGpuMs();
			if (gpuMs >= 0.0)
				ImGui::Text("GPU: %.3f ms per present (%s)", gpuMs, platform::gpu::getBackendName(mContext.mWindow->getBackendType()));
			else
				ImGui::Text("GPU: not measured by the %s renderer", platform::gpu::getBackendName(mContext.mWindow->getBackendType()));
			if (const double waitMs = mContext.mWindow->getCpuWaitMs(); waitMs >= 0.0)
				ImGui::Text("CPU waiting for the GPU: %.3f ms per present", waitMs);
			if (uint64 usage = 0, budget = 0; mContext.mWindow->getGpuMemory(usage, budget))
				ImGui::Text("GPU memory: %.1f of %.1f MB (the budget)%s", usage / 1048576.0, budget / 1048576.0, (usage > budget) ? ", over it" : "");
			ImGui::Text("Display: %.3f Hz, V-Sync %s", mContext.mWindow->getDisplayRefreshRate(), mContext.mWindow->getVSync() ? "on" : "off");
		}
		if (nullptr != mContext.mAudio && mContext.mAudio->isOpen())
		{
			ImGui::Text("Audio: %d Hz, queue %.1f ms (target %d), rate x%.5f, dropped %llu frames",
				mContext.mAudio->getSampleRate(), mContext.mAudio->getQueuedMs(), mContext.mAudio->getLatencyMs(), mContext.mAudio->getRateRatio(),
				static_cast<unsigned long long>(mContext.mAudio->getDroppedFrames()));
		}
		else
		{
			ImGui::TextUnformatted("Audio: off");
		}
		ImGui::End();
	}

	void DevMode::drawLogWindow()
	{
		if (!ImGui::Begin("Log", &mShowLog))
		{
			ImGui::End();
			return;
		}

		static const char* const LEVELS[] = { "trace", "debug", "info", "warning", "error" };
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
		ImGui::Combo("##level", &mLogMinLevel, LEVELS, IM_ARRAYSIZE(LEVELS));
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
		ImGui::InputTextWithHint("##filter", "filter", mLogFilter, sizeof(mLogFilter));
		ImGui::SameLine();
		const bool copy = ImGui::Button("Copy");
		ImGui::SameLine();
		if (ImGui::Button("Clear"))
		{
			std::lock_guard lock(mLogMutex);
			mLogLines.clear();
		}
		ImGui::Separator();

		if (ImGui::BeginChild("##lines", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
		{
			std::lock_guard lock(mLogMutex);
			std::vector<const LogLine*> visible;
			visible.reserve(mLogLines.size());
			for (const LogLine& line : mLogLines)
			{
				if (line.mLevel >= mLogMinLevel && (mLogFilter[0] == '\0' || line.mText.find(mLogFilter) != std::string::npos))
					visible.push_back(&line);
			}
			if (copy)
			{
				std::string text;
				for (const LogLine* line : visible)
					text += line->mText + "\n";
				ImGui::SetClipboardText(text.c_str());
			}

			const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(visible.size()));
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
				{
					ImGui::PushStyleColor(ImGuiCol_Text, getLevelColor(visible[i]->mLevel));
					ImGui::TextUnformatted(visible[i]->mText.c_str());
					ImGui::PopStyleColor();
				}
			}
			if (atBottom || mLogScrollToBottom)
				ImGui::SetScrollHereY(1.0f);
			mLogScrollToBottom = false;
		}
		ImGui::EndChild();
		ImGui::End();
	}

	void DevMode::drawTimeWindow()
	{
		if (!ImGui::Begin("Time", &mShowTime))
		{
			ImGui::End();
			return;
		}
		ImGui::Checkbox("Paused (F9)", &mTime.mPaused);
		ImGui::SameLine();
		if (ImGui::Button("Step (F10)"))
		{
			mTime.mPaused = true;
			++mTime.mStepFrames;
		}
		ImGui::SliderFloat("Speed", &mTime.mSpeed, 0.05f, 8.0f, "x%.2f", ImGuiSliderFlags_Logarithmic);
		for (float speed : { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f })
		{
			const std::string label = std::format("x{}", speed);
			if (ImGui::Button(label.c_str()))
				mTime.mSpeed = speed;
			ImGui::SameLine();
		}
		ImGui::NewLine();
		ImGui::TextDisabled("Hold Tab: x4, hold Backspace: x0.25");
		ImGui::Text("Frame %llu", static_cast<unsigned long long>(mFrameNumber));
		if (mContext.mDrawPerformance)
			mContext.mDrawPerformance();
		ImGui::End();
	}

	void DevMode::drawInputWindow()
	{
		if (!ImGui::Begin("Input", &mShowInput))
		{
			ImGui::End();
			return;
		}
		if (nullptr != mContext.mInput)
		{
			const platform::Input& input = *mContext.mInput;
			std::string keys;
			for (int key = 0; key < platform::KEY_COUNT; ++key)
			{
				if (input.isKeyDown(key))
					keys += std::format("{}{}", keys.empty() ? "" : ", ", SDL_GetScancodeName(SDL_Scancode(key)));
			}
			ImGui::Text("Keys: %s", keys.empty() ? "-" : keys.c_str());
			ImGui::Text("Mouse: %.0f, %.0f  buttons %s%s%s", input.getMouseX(), input.getMouseY(), input.isMouseDown(0) ? "L" : "-",
				input.isMouseDown(1) ? "M" : "-", input.isMouseDown(2) ? "R" : "-");
			ImGui::Separator();
			if (input.getGamepads().empty())
				ImGui::TextDisabled("No gamepads connected");
			for (const platform::GamepadState& pad : input.getGamepads())
			{
				std::string buttons;
				for (int b = 0; b < platform::GAMEPAD_BUTTON_COUNT; ++b)
				{
					if (pad.mButtons[size_t(b)])
						buttons += std::format("{}{}", buttons.empty() ? "" : " ", SDL_GetGamepadStringForButton(SDL_GamepadButton(b)));
				}
				ImGui::Text("%s: %s  axes %.2f %.2f / %.2f %.2f", pad.mName.c_str(), buttons.empty() ? "-" : buttons.c_str(),
					pad.mAxes[0], pad.mAxes[1], pad.mAxes[2], pad.mAxes[3]);
			}
		}
		if (mContext.mDrawInput)
		{
			ImGui::Separator();
			mContext.mDrawInput();
		}
		ImGui::End();
	}

	void DevMode::drawDisplayWindow()
	{
		if (!ImGui::Begin("Display", &mShowDisplay))
		{
			ImGui::End();
			return;
		}
		platform::Window& window = *mContext.mWindow;

		// The graphics backend: switched between two frames by the Application
		int backend = static_cast<int>(window.getBackendType());
		if (ImGui::Combo("Renderer", &backend, "software\0opengl-software\0opengl\0vulkan\0d3d11\0d3d12\0") && mContext.mOnRendererRequested)
			mContext.mOnRendererRequested(static_cast<platform::gpu::BackendType>(backend));
		ImGui::TextWrapped("%s", window.getBackendDescription().c_str());
		ImGui::Separator();

		platform::Presentation presentation = window.getPresentation();
		int scaling = static_cast<int>(presentation.mScaling);
		int aspect = static_cast<int>(presentation.mAspect);
		int filter = static_cast<int>(presentation.mFilter);
		int shader = static_cast<int>(presentation.mShader);
		bool changed = false;
		changed |= ImGui::Combo("Scaling", &scaling, "Fit\0Integer\0Stretch\0");
		changed |= ImGui::Combo("Aspect", &aspect, "Square pixels\0TV 4:3\0NTSC pixel aspect\0");
		changed |= ImGui::Combo("Filter", &filter, "Pixel art\0Nearest\0Linear\0");
		changed |= ImGui::Combo("Screen shader", &shader, "None\0Scanlines\0CRT\0Scale2x\0");
		if (shader != 0 && window.getBackendType() == platform::gpu::BackendType::Software)
			ImGui::TextDisabled("(not on the software renderer)");
		if (changed)
		{
			presentation.mScaling = static_cast<platform::ScalingMode>(scaling);
			presentation.mAspect = static_cast<platform::AspectMode>(aspect);
			presentation.mFilter = static_cast<platform::FilterMode>(filter);
			presentation.mShader = static_cast<platform::ScreenShader>(shader);
			window.setPresentation(presentation);
		}

		bool fullscreen = window.isFullscreen();
		if (ImGui::Checkbox("Fullscreen (F11)", &fullscreen))
			window.setFullscreen(fullscreen);

		bool vsync = window.getVSync();
		if (ImGui::Checkbox("V-Sync", &vsync))
		{
			window.setVSync(vsync);
			if (mContext.mOnDisplayChanged)
				mContext.mOnDisplayChanged();
		}
		ImGui::Text("Display %.3f Hz", window.getDisplayRefreshRate());
		if (mContext.mDrawDisplay)
			mContext.mDrawDisplay();
		ImGui::End();
	}

}
