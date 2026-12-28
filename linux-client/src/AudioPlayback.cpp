#include "AudioPlayback.h"
#include <pulse/simple.h>
#include <pulse/error.h>
#include <algorithm>

using namespace FreakDisplay;

bool AudioPlayback::Start(uint32_t sampleRate, uint8_t channels)
{
    Stop();

    pa_sample_spec spec;
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = sampleRate;
    spec.channels = channels;

    int error = 0;
    pa_simple* handle = pa_simple_new(
        nullptr,                // default server
        "FreakDisplay",         // application name
        PA_STREAM_PLAYBACK,
        nullptr,                // default output device
        "FreakDisplay Client",  // stream description
        &spec, nullptr, nullptr, &error);

    if (!handle) return false;
    m_pulseHandle = handle;
    m_running = true;
    m_thread = std::thread(&AudioPlayback::ThreadProc, this);
    return true;
}

void AudioPlayback::Push(const int16_t* samples, size_t count)
{
    std::lock_guard<std::mutex> lk(m_queueMutex);
    m_queue.insert(m_queue.end(), samples, samples + count);

    if (m_queue.size() > kMaxQueuedSamples)
    {
        // Sustained lag: drop the oldest excess rather than let latency grow
        // unbounded. An occasional audible glitch here is preferable to
        // audio drifting seconds behind the (already-best-effort) video.
        size_t excess = m_queue.size() - kMaxQueuedSamples;
        m_queue.erase(m_queue.begin(), m_queue.begin() + excess);
    }

    m_queueCv.notify_one();
}

void AudioPlayback::ThreadProc()
{
    auto* handle = static_cast<pa_simple*>(m_pulseHandle);
    std::vector<int16_t> chunk;
    chunk.reserve(2048);

    while (m_running)
    {
        {
            std::unique_lock<std::mutex> lk(m_queueMutex);
            m_queueCv.wait_for(lk, std::chrono::milliseconds(50), [this] { return !m_queue.empty() || !m_running; });
            if (!m_running) break;
            if (m_queue.empty()) continue;

            size_t take = std::min(m_queue.size(), (size_t)2048);
            chunk.assign(m_queue.begin(), m_queue.begin() + take);
            m_queue.erase(m_queue.begin(), m_queue.begin() + take);
        }

        int error = 0;
        pa_simple_write(handle, chunk.data(), chunk.size() * sizeof(int16_t), &error);
    }
}

void AudioPlayback::Stop()
{
    m_running = false;
    m_queueCv.notify_all();
    if (m_thread.joinable()) m_thread.join();
    if (m_pulseHandle)
    {
        pa_simple_free(static_cast<pa_simple*>(m_pulseHandle));
        m_pulseHandle = nullptr;
    }
    std::lock_guard<std::mutex> lk(m_queueMutex);
    m_queue.clear();
}
