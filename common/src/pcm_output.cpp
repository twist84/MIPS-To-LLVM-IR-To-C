#include "mips/pcm_output.h"

#include "raudio.h"

#include <atomic>
#include <cstring>

namespace mips
{
struct c_pcm_output::s_impl
{
    static std::atomic<s_impl*> m_active;
    AudioStream m_stream{};
    void* m_user = nullptr;
    t_reader m_read = nullptr;
    bool m_ready = false;
    uint32_t m_device_rate = 0u;
    uint32_t m_device_channels = 0u;

    static void callback(void* data, unsigned int frames)
    {
        auto* samples = static_cast<int16_t*>(data);
        s_impl* active = m_active.load(std::memory_order_acquire);
        if (active != nullptr)
        {
            active->m_read(active->m_user, samples, frames);
        }
        else
        {
            std::memset(samples, 0, sizeof(int16_t) * 2u * frames);
        }
    }
};

std::atomic<c_pcm_output::s_impl*> c_pcm_output::s_impl::m_active{nullptr};

c_pcm_output::c_pcm_output() = default;

c_pcm_output::~c_pcm_output()
{
    shutdown();
}

bool c_pcm_output::start(uint32_t sample_rate, void* user, t_reader reader)
{
    if (m_impl != nullptr)
    {
        return m_impl->m_ready;
    }
    if (sample_rate == 0u || reader == nullptr)
    {
        m_status = "invalid_format";
        return false;
    }

    m_impl = std::make_unique<s_impl>();
    m_impl->m_user = user;
    m_impl->m_read = reader;
    s_impl* expected = nullptr;
    if (!s_impl::m_active.compare_exchange_strong(expected, m_impl.get(),
            std::memory_order_acq_rel))
    {
        m_status = "already_active";
        return false;
    }

    InitAudioDevice();
    if (!IsAudioDeviceReady())
    {
        s_impl::m_active.store(nullptr, std::memory_order_release);
        m_status = "device_failed";
        return false;
    }

    m_impl->m_stream = LoadAudioStream(sample_rate, 16u, 2u);
    if (!IsAudioStreamValid(m_impl->m_stream))
    {
        CloseAudioDevice();
        s_impl::m_active.store(nullptr, std::memory_order_release);
        m_status = "stream_failed";
        return false;
    }

    m_impl->m_device_rate = raudio_device_sample_rate();
    m_impl->m_device_channels = raudio_device_channels();
    SetAudioStreamCallback(m_impl->m_stream, &s_impl::callback);
    PlayAudioStream(m_impl->m_stream);
    m_impl->m_ready = true;
    m_status = "ready";
    return true;
}

void c_pcm_output::pause()
{
    if (m_impl != nullptr && m_impl->m_ready)
    {
        PauseAudioStream(m_impl->m_stream);
    }
}

void c_pcm_output::resume()
{
    if (m_impl != nullptr && m_impl->m_ready)
    {
        ResumeAudioStream(m_impl->m_stream);
    }
}

void c_pcm_output::shutdown()
{
    if (m_impl != nullptr && m_impl->m_ready)
    {
        UnloadAudioStream(m_impl->m_stream);
        CloseAudioDevice();
        s_impl::m_active.store(nullptr, std::memory_order_release);
        m_impl->m_ready = false;
    }
}

uint32_t c_pcm_output::device_rate() const
{
    return m_impl != nullptr ? m_impl->m_device_rate : 0u;
}

uint32_t c_pcm_output::device_channels() const
{
    return m_impl != nullptr ? m_impl->m_device_channels : 0u;
}
}
