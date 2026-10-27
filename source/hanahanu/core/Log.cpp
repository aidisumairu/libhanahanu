/*
*	Logging (see Log.h).
*/

#include "hanahanu/core/Log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <vector>

#if defined(__ANDROID__)
	#include <android/log.h>
#endif


namespace hanahanu::log
{

	namespace
	{
		std::atomic<Level> gMinLevel = Level::Info;
		std::mutex gMutex;
		bool gConsoleOutput = true;
		FILE* gFile = nullptr;
		std::vector<std::pair<int, Listener>> gListeners;
		int gNextListenerId = 1;
		const std::chrono::steady_clock::time_point gStartTime = std::chrono::steady_clock::now();
	}


	const char* getLevelName(Level level)
	{
		switch (level)
		{
			case Level::Trace:		return "trace";
			case Level::Debug:		return "debug";
			case Level::Info:		return "info";
			case Level::Warning:	return "warning";
			case Level::Error:		return "error";
		}
		return "?";
	}

	bool parseLevel(std::string_view text, Level& outLevel)
	{
		for (Level level : { Level::Trace, Level::Debug, Level::Info, Level::Warning, Level::Error })
		{
			if (text == getLevelName(level))
			{
				outLevel = level;
				return true;
			}
		}
		return false;
	}

	void setMinLevel(Level level)
	{
		gMinLevel = level;
	}

	Level getMinLevel()
	{
		return gMinLevel;
	}

	void setConsoleOutput(bool enabled)
	{
		std::lock_guard lock(gMutex);
		gConsoleOutput = enabled;
	}

	bool openFile(const std::filesystem::path& path)
	{
		std::lock_guard lock(gMutex);
		if (nullptr != gFile)
		{
			fclose(gFile);
			gFile = nullptr;
		}
	#ifdef _WIN32
		gFile = _wfopen(path.c_str(), L"w");
	#else
		gFile = fopen(path.c_str(), "w");
	#endif
		return (nullptr != gFile);
	}

	void closeFile()
	{
		std::lock_guard lock(gMutex);
		if (nullptr != gFile)
		{
			fclose(gFile);
			gFile = nullptr;
		}
	}

	int addListener(Listener listener)
	{
		std::lock_guard lock(gMutex);
		const int id = gNextListenerId++;
		gListeners.emplace_back(id, std::move(listener));
		return id;
	}

	void removeListener(int id)
	{
		std::lock_guard lock(gMutex);
		std::erase_if(gListeners, [id](const auto& entry) { return entry.first == id; });
	}

	void write(Level level, std::string_view message)
	{
		if (!isEnabled(level))
			return;

		// "[  12.345] warning: message"
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - gStartTime).count();
		const std::string line = std::format("[{:8.3f}] {}: {}\n", seconds, getLevelName(level), message);

		std::lock_guard lock(gMutex);
		if (gConsoleOutput)
		{
#if defined(__ANDROID__)
			// (Android's console is logcat: stderr goes nowhere)
			__android_log_write(ANDROID_LOG_INFO, "hanahanu", line.c_str());
#else
			fputs(line.c_str(), stderr);
#endif
		}
		if (nullptr != gFile)
		{
			fputs(line.c_str(), gFile);
			fflush(gFile);		// the log is for diagnosis: keep it complete if the program crashes
		}
		for (const auto& [id, listener] : gListeners)
		{
			listener(level, message);
		}
	}

}
