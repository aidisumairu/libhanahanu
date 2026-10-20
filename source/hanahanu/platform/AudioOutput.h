/*
*	Audio output: 16-bit stereo samples from the game, played through an SDL3 audio stream.
*
*	The game writes each frame's samples (at the output rate, e.g. 801 per frame at 48 kHz and 59.92 fps). The SDL
*	stream is the queue and the resampler to the device's format. Rate control keeps the queue near the latency target:
*	the playback rate is nudged by up to +-0.5 % (SDL_SetAudioStreamFrequencyRatio), which absorbs the locked frame
*	pacing's 60 / 59.92 and the clocks' drift without audible pitch change or gaps. A queue far over the target (a stall,
*	fast forward) is cut back.
*/

#pragma once

#include "hanahanu/core/Types.h"


struct SDL_AudioStream;

namespace hanahanu::platform
{

	class AudioOutput
	{
	public:
		bool open(int sampleRate, int latencyMs);	// default playback device; false (logged) without one
		void close();
		bool isOpen() const							{ return nullptr != mStream; }

		int getSampleRate() const					{ return mSampleRate; }
		int getLatencyMs() const					{ return mLatencyMs; }

		// Appends interleaved stereo frames (left, right); dropped while the queue is far over the target
		void write(const int16* samples, size_t frameCount);

		// Once per main loop pass: rate control
		void update();

		void setPaused(bool paused);
		void setVolume(float volume);				// 0..1 (the device stream's gain)
		void clear();								// drops the queue (after a pause, a load state)

		// Monitoring (dev overlay)
		double getQueuedMs() const;
		float getRateRatio() const					{ return mRatio; }
		uint64 getDroppedFrames() const				{ return mDroppedFrames; }

	private:
		SDL_AudioStream* mStream = nullptr;
		int mSampleRate = 48000;
		int mLatencyMs = 64;
		float mRatio = 1.0f;
		bool mPaused = false;
		uint64 mDroppedFrames = 0;
	};

}
