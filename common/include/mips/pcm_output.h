#pragma once

#include <cstdint>
#include <memory>

namespace mips
{
// Host output for interleaved signed 16-bit stereo PCM. The reader runs
// on the audio thread and must fill every requested frame.
class c_pcm_output final
{
public:
    using t_reader = void (*)(void*, int16_t*, uint32_t);

    c_pcm_output();
    ~c_pcm_output();
    c_pcm_output(const c_pcm_output&) = delete;
    c_pcm_output& operator=(const c_pcm_output&) = delete;

    bool start(uint32_t sample_rate, void* user, t_reader reader);
    void pause();
    void resume();
    void shutdown();

    const char* status() const { return m_status; }
    uint32_t device_rate() const;
    uint32_t device_channels() const;

private:
    struct s_impl;
    std::unique_ptr<s_impl> m_impl;
    const char* m_status = "disabled";
};
}
