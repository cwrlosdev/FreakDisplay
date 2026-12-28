#pragma once
// AudioPlayback.h
//
// Plays the optional audio stream via PulseAudio's "simple" synchronous
// API -- the lightest-weight way to get PCM onto the speakers on virtually
// any Linux desktop (Lubuntu included), with no event-loop/callback
// plumbing to get wrong. Incoming PCM chunks are pushed onto a small
// bounded queue by the network thread and drained by a dedicated playback
// thread that blocks on pa_simple_write(); if the queue backs up (sustained
// network jitter), oldest chunks are dropped to keep audio latency bounded
// rather than slowly drifting further and further behind the video.

#include <cstdint>
#include <vector>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>

namespace FreakDisplay
{
    class AudioPlayback
    {
    public:
        bool Start(uint32_t sampleRate, uint8_t channels);
        void Push(const int16_t* samples, size_t count);
        void Stop();
        ~AudioPlayback() { Stop(); }

    private:
        void ThreadProc();

        void* m_pulseHandle = nullptr; // pa_simple*, opaque here to keep pulse/simple.h out of this header
        std::thread m_thread;
        std::atomic<bool> m_running{ false };

        std::deque<int16_t> m_queue;
        std::mutex m_queueMutex;
        std::condition_variable m_queueCv;
        static constexpr size_t kMaxQueuedSamples = 48000 * 2 * 1; // ~1s of 48kHz stereo
    };
}
