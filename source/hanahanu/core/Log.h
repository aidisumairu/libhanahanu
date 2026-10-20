/*
*	Logging: levels, std::format messages, output to the console (stderr) and an optional log file.
*
*	HANAHANU_LOG_INFO("Loaded {} ({} bytes)", name, size);
*
*	Messages below the minimum level are not formatted. Thread-safe (the audio thread logs too).
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <filesystem>
#include <format>
#include <functional>
#include <string_view>


namespace hanahanu::log
{

	enum class Level : uint8
	{
		Trace,
		Debug,
		Info,
		Warning,
		Error,
	};

	const char* getLevelName(Level level);
	bool parseLevel(std::string_view text, Level& outLevel);	// "trace", "debug", "info", "warning", "error"

	void setMinLevel(Level level);
	Level getMinLevel();
	inline bool isEnabled(Level level)  { return level >= getMinLevel(); }

	// Outputs
	void setConsoleOutput(bool enabled);					// stderr; on by default
	bool openFile(const std::filesystem::path& path);		// replaces an open log file; false if it can't be created
	void closeFile();

	// Extra receivers of every written line (the dev mode's log console, tests); may be called from any thread
	using Listener = std::function<void(Level level, std::string_view message)>;
	int addListener(Listener listener);		// returns an id for removeListener
	void removeListener(int id);

	void write(Level level, std::string_view message);

	template<typename... Args>
	void print(Level level, std::format_string<Args...> format, Args&&... args)
	{
		if (isEnabled(level))
			write(level, std::format(format, std::forward<Args>(args)...));
	}

}


#define HANAHANU_LOG_TRACE(...)		::hanahanu::log::print(::hanahanu::log::Level::Trace, __VA_ARGS__)
#define HANAHANU_LOG_DEBUG(...)		::hanahanu::log::print(::hanahanu::log::Level::Debug, __VA_ARGS__)
#define HANAHANU_LOG_INFO(...)		::hanahanu::log::print(::hanahanu::log::Level::Info, __VA_ARGS__)
#define HANAHANU_LOG_WARNING(...)		::hanahanu::log::print(::hanahanu::log::Level::Warning, __VA_ARGS__)
#define HANAHANU_LOG_ERROR(...)		::hanahanu::log::print(::hanahanu::log::Level::Error, __VA_ARGS__)
