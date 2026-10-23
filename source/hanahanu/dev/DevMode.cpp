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
#include <cstring>
#include <format>


namespace hanahanu::dev
{

	namespace
	{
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
		mPassMs.assign(HISTORY_SIZE, 0.0f);
		mGameMs.assign(HISTORY_SIZE, 0.0f);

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
		mPassMs[mHistoryPosition] = static_cast<float>(passSeconds * 1000.0);
		mGameMs[mHistoryPosition] = (framesRun > 0) ? static_cast<float>(gameSeconds * 1000.0 / framesRun) : 0.0f;
		mHistoryPosition = (mHistoryPosition + 1) % HISTORY_SIZE;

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
			for (Panel& panel : mPanels)
			{
				if (!panel.mOpen)
					continue;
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
			const size_t last = (mHistoryPosition + HISTORY_SIZE - 1) % HISTORY_SIZE;
			ImGui::Text("%.2f fps game, %.1f presents/s", mGameFps, mPresentFps);
			ImGui::Text("game %.2f ms/frame", mGameMs[last]);
			if (nullptr != mContext.mWindow && mContext.mWindow->getGpuMs() >= 0.0)
				ImGui::Text("gpu %.2f ms/present", mContext.mWindow->getGpuMs());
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

	void DevMode::drawPerformanceWindow()
	{
		if (!ImGui::Begin("Performance", &mShowPerformance))
		{
			ImGui::End();
			return;
		}
		const float width = ImGui::GetContentRegionAvail().x;
		const float height = ImGui::GetFontSize() * 4.0f;
		const int offset = static_cast<int>(mHistoryPosition);

		float maxPass = 0.0f;
		for (float value : mPassMs)
			maxPass = std::max(maxPass, value);
		const std::string passLabel = std::format("pass interval (max {:.2f} ms)", maxPass);
		ImGui::PlotLines("##pass", mPassMs.data(), static_cast<int>(HISTORY_SIZE), offset, passLabel.c_str(), 0.0f, std::max(40.0f, maxPass), ImVec2(width, height));

		float maxGame = 0.0f;
		for (float value : mGameMs)
			maxGame = std::max(maxGame, value);
		const std::string gameLabel = std::format("game time per frame (max {:.3f} ms)", maxGame);
		ImGui::PlotLines("##game", mGameMs.data(), static_cast<int>(HISTORY_SIZE), offset, gameLabel.c_str(), 0.0f, std::max(1.0f, maxGame), ImVec2(width, height));

		if (nullptr != mContext.mWindow)
		{
			const double gpuMs = mContext.mWindow->getGpuMs();
			if (gpuMs >= 0.0)
				ImGui::Text("GPU: %.3f ms per present (%s)", gpuMs, platform::gpu::getBackendName(mContext.mWindow->getBackendType()));
			else
				ImGui::Text("GPU: not measured by the %s renderer", platform::gpu::getBackendName(mContext.mWindow->getBackendType()));
			if (const double waitMs = mContext.mWindow->getCpuWaitMs(); waitMs >= 0.0)
				ImGui::Text("CPU waiting for the GPU: %.3f ms per present", waitMs);
		}
		ImGui::Text("Game: %.3f fps, presents: %.2f/s", mGameFps, mPresentFps);
		if (nullptr != mContext.mWindow)
			ImGui::Text("Display: %.3f Hz, V-Sync %s", mContext.mWindow->getDisplayRefreshRate(), mContext.mWindow->getVSync() ? "on" : "off");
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
