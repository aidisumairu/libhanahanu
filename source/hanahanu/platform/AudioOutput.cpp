/*
*	Audio output (see AudioOutput.h).
*/

#include "hanahanu/platform/AudioOutput.h"
#include "hanahanu/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>


namespace hanahanu::platform
{

	namespace
	{
		static const constexpr int BYTES_PER_FRAME = 4;			// 16-bit stereo
		static const constexpr float MAX_RATE_DEVIATION = 0.005f;
		static const constexpr double MAX_QUEUE_FACTOR = 3.0;	// queue limit: 3x the latency target
	}


	bool AudioOutput::open(int sampleRate, int latencyMs)
	{
		close();
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
		{
			HANAHANU_LOG_ERROR("SDL audio subsystem: {}", SDL_GetError());
			return false;
		}

		mSampleRate = sampleRate;
		mLatencyMs = std::clamp(latencyMs, 16, 500);
		const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, sampleRate };
		mStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
		if (nullptr == mStream)
		{
			HANAHANU_LOG_WARNING("No audio output: {}", SDL_GetError());
			SDL_QuitSubSystem(SDL_INIT_AUDIO);
			return false;
		}

		SDL_AudioSpec deviceSpec;
		int deviceFrames = 0;
		if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(mStream), &deviceSpec, &deviceFrames))
			HANAHANU_LOG_INFO("Audio output: {} Hz stereo, device {} Hz, {} channels, {} frame buffer; latency target {} ms", sampleRate, deviceSpec.freq, deviceSpec.channels, deviceFrames, mLatencyMs);

		mRatio = 1.0f;
		mPaused = false;
		SDL_ResumeAudioStreamDevice(mStream);
		return true;
	}

	void AudioOutput::close()
	{
		if (nullptr == mStream)
			return;
		SDL_DestroyAudioStream(mStream);
		mStream = nullptr;
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
	}

	void AudioOutput::write(const int16* samples, size_t frameCount)
	{
		if (nullptr == mStream || frameCount == 0)
			return;
		if (getQueuedMs() > mLatencyMs * MAX_QUEUE_FACTOR)
		{
			mDroppedFrames += frameCount;
			return;
		}
		SDL_PutAudioStreamData(mStream, samples, static_cast<int>(frameCount * BYTES_PER_FRAME));
	}

	void AudioOutput::update()
	{
		if (nullptr == mStream || mPaused)
			return;

		// Proportional control: a queue above the target plays slightly faster, below it slightly slower
		const double error = (getQueuedMs() - mLatencyMs) / mLatencyMs;
		const float target = 1.0f + std::clamp(static_cast<float>(error) * MAX_RATE_DEVIATION, -MAX_RATE_DEVIATION, MAX_RATE_DEVIATION);
		mRatio += (target - mRatio) * 0.05f;		// smoothed: no audible steps
		SDL_SetAudioStreamFrequencyRatio(mStream, mRatio);
	}

	void AudioOutput::setPaused(bool paused)
	{
		if (nullptr == mStream || paused == mPaused)
			return;
		mPaused = paused;
		if (paused)
			SDL_PauseAudioStreamDevice(mStream);
		else
			SDL_ResumeAudioStreamDevice(mStream);
	}

	void AudioOutput::setVolume(float volume)
	{
		if (nullptr != mStream)
			SDL_SetAudioStreamGain(mStream, std::clamp(volume, 0.0f, 1.0f));
	}

	void AudioOutput::clear()
	{
		if (nullptr != mStream)
			SDL_ClearAudioStream(mStream);
	}

	double AudioOutput::getQueuedMs() const
	{
		if (nullptr == mStream)
			return 0.0;
		const int bytes = SDL_GetAudioStreamQueued(mStream);
		return (bytes > 0) ? bytes * 1000.0 / (BYTES_PER_FRAME * mSampleRate) : 0.0;
	}

}
