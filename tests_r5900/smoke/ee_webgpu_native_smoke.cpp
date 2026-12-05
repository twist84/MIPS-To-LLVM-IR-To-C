// Native GPU execution test; no browser, SDL, display server, or game ELF.
// Uses the original wgpu-native GS compute transfer/display passes.
#include "ps2_webgpu/gs/gpu/gpu.hpp"
#include "ps2_webgpu/gs/gpu/ordered_tile_bins.hpp"
#include "ps2_webgpu/gs/gpu/vram_block_mask.hpp"
#include "ee_gs.h"
#include "ee_webgpu_bridge.h"
#include "ee_runtime_profile.h"

#include <algorithm>
#include <array>

#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
bool write_register(ee::c_ee_gs_state& gs, uint32_t reg, uint64_t value)
{
    ee::s_ee_gif_event event{};
    event.m_type = ee::e_ee_gif_event_type::packed;
    event.m_register = 0xeu;
    event.m_word0 = value;
    event.m_word1 = reg;
    const std::array<uint8_t, 16> bytes{};
    return gs.consume(&event, 1u, bytes.data(), 1u);
}

bool write_image(ee::c_ee_gs_state& gs, const uint8_t* bytes, uint32_t qwc)
{
    ee::s_ee_gif_event event{};
    event.m_type = ee::e_ee_gif_event_type::image;
    event.m_qwc = qwc;
    return gs.consume(&event, 1u, bytes, qwc);
}

bool test_uniform_feedback_snapshot()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x200u;
    constexpr uint32_t word = fb * 64u;
    std::vector<uint32_t> raw, clut, actual;
    uint32_t scale = 0u;
    gpu::read_state(raw, scale, clut);
    if (scale < 2u || raw.size() != (kMemorySize / 4u) * scale * scale)
    {
        return false;
    }
    const uint32_t samples = scale * scale;
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{31} << 48u);
    state.ctx[0].zbuf = uint64_t{1} << 32u;
    state.ctx[0].tex0 = fb | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
    Vertex point{};
    point.x = 16u;
    point.a = 0x80u;
    const auto before = gpu::uniform_snapshot_stats();
    for (const bool divergent : {false, true})
    {
        std::fill(raw.begin(), raw.end(), 0u);
        for (uint32_t k = 0u; k < samples; ++k)
        {
            raw[word * samples + k] = 0x80000050u + (divergent ? k : 0u);
        }
        gpu::write_state(raw, scale, clut);
        ++g_setup_generation;
        gpu::draw(state, &point, 1);
        gpu::read_state(actual, scale, clut);
        for (uint32_t k = 0u; k < samples; ++k)
        {
            if (actual[word * samples + k] != raw[word * samples + k] ||
                actual[(word + 1u) * samples + k] != raw[word * samples + k])
            {
                std::fprintf(stderr, "GS feedback snapshot sample mismatch divergent=%u sample=%u source=%08x dest=%08x expected=%08x\n",
                    divergent ? 1u : 0u, k, actual[word * samples + k],
                    actual[(word + 1u) * samples + k], raw[word * samples + k]);
                return false;
            }
        }
    }
    const auto after = gpu::uniform_snapshot_stats();
    const char* option = std::getenv("PS2_GS_UNIFORM_SNAPSHOT");
    const bool enabled = option != nullptr && std::strcmp(option, "1") == 0;
    if (after.m_candidates - before.m_candidates != (enabled ? 2u : 0u) ||
        after.m_admitted - before.m_admitted != (enabled ? 1u : 0u) ||
        after.m_words_saved - before.m_words_saved != (enabled ? 2048u * (samples - 1u) : 0u))
    {
        std::fprintf(stderr, "GS uniform snapshot counters candidates=%llu admitted=%llu saved=%llu\n",
            static_cast<unsigned long long>(after.m_candidates - before.m_candidates),
            static_cast<unsigned long long>(after.m_admitted - before.m_admitted),
            static_cast<unsigned long long>(after.m_words_saved - before.m_words_saved));
        return false;
    }
    std::puts("GS uniform feedback snapshot and divergent coverage: PASS");
    return true;
}

bool test_uniform_sample_copy()
{
    using namespace ps2::gs;
    constexpr uint32_t uniform_bp = 0x100u, divergent_bp = 0x120u;
    constexpr uint32_t uniform_dst = 0x140u, divergent_dst = 0x160u;
    constexpr uint32_t propagated_dst = 0x180u, raster_dst = 0x1a0u;
    std::vector<uint32_t> raw, clut, actual;
    uint32_t scale = 0u;
    gpu::read_state(raw, scale, clut);
    if (scale < 2u || raw.size() != (kMemorySize / 4u) * scale * scale)
    {
        return false;
    }
    const uint32_t samples = scale * scale;
    std::fill(raw.begin(), raw.end(), 0u);
    for (uint32_t word = 0u; word < 64u; ++word)
    {
        for (uint32_t k = 0u; k < samples; ++k)
        {
            raw[(uniform_bp * 64u + word) * samples + k] = 0x80001000u + word;
            raw[(divergent_bp * 64u + word) * samples + k] = 0x80002000u + word * 16u + k;
        }
    }
    gpu::write_state(raw, scale, clut);
    State state{};
    state.trxreg = 8u | (uint64_t{8} << 32u);
    const auto copy = [&](uint32_t src, uint32_t dst)
    {
        state.bitbltbuf = src | (uint64_t{1} << 16u) |
            (uint64_t{dst} << 32u) | (uint64_t{1} << 48u);
        gpu::local_copy(state);
    };
    const auto equal_block = [&](const std::vector<uint32_t>& expected, uint32_t src, uint32_t dst)
    {
        return std::equal(expected.begin() + src * 64u * samples,
            expected.begin() + (src + 1u) * 64u * samples,
            actual.begin() + dst * 64u * samples);
    };
    const auto before = gpu::uniform_copy_stats();
    copy(uniform_bp, uniform_dst);
    copy(divergent_bp, divergent_dst);
    copy(divergent_dst, propagated_dst);
    gpu::read_state(actual, scale, clut);
    if (!equal_block(raw, uniform_bp, uniform_dst) ||
        !equal_block(raw, divergent_bp, divergent_dst) ||
        !equal_block(raw, divergent_bp, propagated_dst))
    {
        std::fprintf(stderr, "GS uniform/divergent copy sample mismatch\n");
        return false;
    }
    // Raster writes invalidate the complete physical block, including
    // pending draws flushed by the following local copy.
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (uniform_dst / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    state.ctx[0].zbuf = uint64_t{1} << 32u;
    Vertex point{};
    point.r = 0x66u;
    point.a = 0x80u;
    ++g_setup_generation;
    gpu::draw(state, &point, 1);
    copy(uniform_dst, raster_dst);
    gpu::read_state(actual, scale, clut);
    if (actual[uniform_dst * 64u * samples] != 0x80000066u ||
        !equal_block(actual, uniform_dst, raster_dst))
    {
        std::fprintf(stderr, "GS raster invalidation copy sample mismatch\n");
        return false;
    }
    // A fresh restore rebuilds the proof and permits uniform reuse again.
    gpu::write_state(raw, scale, clut);
    copy(uniform_bp, uniform_dst);
    gpu::read_state(actual, scale, clut);
    if (!equal_block(raw, uniform_bp, uniform_dst))
    {
        return false;
    }
    const auto after = gpu::uniform_copy_stats();
    const char* option = std::getenv("PS2_GS_UNIFORM_COPY");
    const bool enabled = option != nullptr && std::strcmp(option, "1") == 0;
    if (after.m_candidates - before.m_candidates != (enabled ? 5u : 0u) ||
        after.m_admitted - before.m_admitted != (enabled ? 2u : 0u) ||
        after.m_source_words_saved - before.m_source_words_saved !=
            (enabled ? 128u * (samples - 1u) : 0u))
    {
        std::fprintf(stderr, "GS uniform copy counters candidates=%llu admitted=%llu saved=%llu\n",
            static_cast<unsigned long long>(after.m_candidates - before.m_candidates),
            static_cast<unsigned long long>(after.m_admitted - before.m_admitted),
            static_cast<unsigned long long>(after.m_source_words_saved - before.m_source_words_saved));
        return false;
    }
    std::puts("GS uniform and divergent sample copy: PASS");
    return true;
}

bool test_scaled_resolve()
{
    using namespace ps2::gs;
    constexpr uint32_t bp = 0x100u, dst = 0x120u;
    constexpr uint32_t offset = bp * 256u, target = dst * 256u;
    std::vector<uint32_t> raw, clut;
    uint32_t scale = 0u;
    gpu::read_state(raw, scale, clut);
    if (scale < 2u || raw.size() != (kMemorySize / 4u) * scale * scale)
    {
        return false;
    }
    std::fill(raw.begin(), raw.end(), 0u);
    const uint32_t samples = scale * scale;
    for (uint32_t word = 0u; word < 4u; ++word)
    {
        for (uint32_t k = 0u; k < samples; ++k)
        {
            raw[(offset / 4u + word) * samples + k] = 0x80001000u + word * 32u + k;
        }
    }
    gpu::write_state(raw, scale, clut);
    std::vector<uint32_t> output(kMemorySize / 4u, 0u);
    auto* bytes = reinterpret_cast<uint8_t*>(output.data());
    const auto read = [&](uint32_t at, uint32_t count)
    {
        return gpu::download_checked(bytes, at, count);
    };
    const auto before = gpu::resolve_reuse_stats();
    if (!read(offset, 16u) || output[offset / 4u] != 0x80001000u ||
        output[offset / 4u + 3u] != 0x80001060u)
    {
        return false;
    }
    output[offset / 4u + 1u] = 0u;
    if (!read(offset + 4u, 4u) || output[offset / 4u + 1u] != 0x80001020u)
    {
        return false;
    }
    // Display writes shared scratch, but cannot modify the host cache.
    std::vector<uint32_t> pixels;
    uint32_t width = 0u, height = 0u;
    const gpu::DisplaySource source{bp, 1u, PSMCT32, 0u, 0u, 1u, 1u, false};
    if (!gpu::display(source, pixels, width, height) || width != scale ||
        height != scale || pixels.size() != samples)
    {
        return false;
    }
    for (uint32_t k = 0u; k < samples; ++k)
    {
        if (pixels[k] != (0xff001000u + k))
        {
            return false;
        }
    }
    if (!read(offset, 16u) ||
        !gpu::download_async(bytes, offset + 8u, 4u, 1u) ||
        !gpu::finish_download(1u) || output[offset / 4u + 2u] != 0x80001040u ||
        !read(offset, 16u))
    {
        return false;
    }
    State state{};
    state.bitbltbuf = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
    state.trxreg = 1u | (uint64_t{1} << 32u);
    const uint32_t uploaded = 0x80000055u;
    gpu::image_begin(state);
    gpu::image_data(reinterpret_cast<const uint8_t*>(&uploaded), sizeof(uploaded));
    if (!read(offset, 4u) || output[offset / 4u] != uploaded)
    {
        return false;
    }
    // A local copy invalidates even when its source is cached.
    if (!read(target, 4u) || output[target / 4u] != 0u)
    {
        return false;
    }
    state.bitbltbuf = bp | (uint64_t{1} << 16u) |
        (uint64_t{dst} << 32u) | (uint64_t{1} << 48u);
    gpu::local_copy(state);
    if (!read(target, 4u) || output[target / 4u] != uploaded)
    {
        return false;
    }
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (dst / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    state.ctx[0].zbuf = uint64_t{1} << 32u;
    Vertex point{};
    point.r = 0x66u;
    point.a = 0x80u;
    ++g_setup_generation;
    gpu::draw(state, &point, 1);
    if (!read(target, 4u) || output[target / 4u] != 0x80000066u)
    {
        return false;
    }
    gpu::write_state(raw, scale, clut);
    if (!read(target, 4u) || output[target / 4u] != 0u)
    {
        return false;
    }
    const auto after = gpu::resolve_reuse_stats();
    const char* option = std::getenv("PS2_GS_RESOLVE_REUSE");
    const bool enabled = option != nullptr && std::strcmp(option, "1") == 0;
    if (after.m_requested - before.m_requested != (enabled ? 9u : 0u) ||
        after.m_hits - before.m_hits != (enabled ? 3u : 0u) ||
        after.m_misses - before.m_misses != (enabled ? 6u : 0u) ||
        after.m_invalidations - before.m_invalidations != (enabled ? 4u : 0u))
    {
        std::fprintf(stderr, "GS scaled resolve counters requested=%llu hits=%llu misses=%llu invalidations=%llu\n",
            static_cast<unsigned long long>(after.m_requested - before.m_requested),
            static_cast<unsigned long long>(after.m_hits - before.m_hits),
            static_cast<unsigned long long>(after.m_misses - before.m_misses),
            static_cast<unsigned long long>(after.m_invalidations - before.m_invalidations));
        return false;
    }
    std::puts("GS scaled resolve and sample preservation: PASS");
    return true;
}

bool compare_clut(ee::c_ee_webgpu_bridge& bridge, bool gpu_only = false)
{
    using namespace ps2::gs;
    gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
                     std::vector<uint32_t>(512u, 0u));
    ee::c_ee_gs_state gs{};
    ee::c_ee_gs_state gpu_gs{};
    auto& target = gpu_only ? gpu_gs : gs;
    target.bind_committed_event_observer(&bridge,
        &ee::c_ee_webgpu_bridge::committed_gif_events);
    if (gpu_only && !gpu_gs.enable_gpu_authority(&bridge,
            &ee::c_ee_webgpu_bridge::read_vram, &ee::c_ee_webgpu_bridge::read_clut))
    {
        return false;
    }
    const auto reg = [&](uint32_t address, uint64_t value)
    {
        return write_register(gs, address, value) &&
            (!gpu_only || write_register(gpu_gs, address, value));
    };
    const auto upload = [&](uint32_t bp, uint32_t cpsm, uint32_t bw,
                            uint32_t x, uint32_t y, uint32_t width,
                            uint32_t height, uint32_t seed)
    {
        const uint32_t qwc = (width * height * (cpsm == 0u ? 4u : 2u) + 15u) / 16u;
        std::vector<uint8_t> bytes(qwc * 16u);
        for (auto& byte : bytes)
        {
            seed = seed * 1664525u + 1013904223u;
            byte = static_cast<uint8_t>(seed >> 24u);
        }
        return reg(0x50u, (uint64_t{bp} << 32u) |
                   (uint64_t{bw} << 48u) | (uint64_t{cpsm} << 56u)) &&
            reg(0x51u, (uint64_t{x} << 32u) | (uint64_t{y} << 48u)) &&
            reg(0x52u, width | (uint64_t{height} << 32u)) &&
            reg(0x53u, 0u) && write_image(gs, bytes.data(), qwc) &&
            (!gpu_only || write_image(gpu_gs, bytes.data(), qwc));
    };
    const auto load = [&](uint32_t address, uint32_t psm, uint32_t cbp,
                          uint32_t cpsm, uint32_t csm, uint32_t csa, uint32_t cld)
    {
        return reg(address, (uint64_t{psm} << 20u) |
            (uint64_t{cbp} << 37u) | (uint64_t{cpsm} << 51u) |
            (uint64_t{csm} << 55u) | (uint64_t{csa} << 56u) |
            (uint64_t{cld} << 61u));
    };
    const auto compare = [&]()
    {
        std::array<uint32_t, 512> actual{};
        if (!gpu::read_clut_checked(actual.data(), actual.size()))
        {
            return false;
        }
        for (size_t i = 0u; i < actual.size(); ++i)
        {
            uint32_t value = 0u;
            if (gpu_only && (gpu_gs.read_clut_entry(static_cast<uint32_t>(i), value) !=
                    gs.state().m_clut_valid[i] ||
                (gs.state().m_clut_valid[i] && value != actual[i])))
            {
                std::fprintf(stderr, "GPU-only CLUT accessor mismatch slot=%zu\n", i);
                return false;
            }
            if (actual[i] != gs.state().m_clut[i])
            {
                std::fprintf(stderr, "CLUT mismatch slot=%zu CPU=%08x GPU=%08x\n",
                    i, gs.state().m_clut[i], actual[i]);
                return false;
            }
        }
        return true;
    };
    constexpr uint32_t bp = 0x100u;
    if (!upload(bp, 0u, 1u, 0u, 0u, 16u, 16u, 1u) ||
        !load(6u, 0x13u, bp, 0u, 0u, 0u, 2u) || !compare() ||
        !upload(bp, 0u, 1u, 0u, 0u, 16u, 16u, 2u) ||
        !load(7u, 0x13u, bp, 0u, 0u, 0u, 4u) ||
        !load(6u, 0x13u, bp, 0u, 0u, 0u, 7u) || !compare() ||
        !load(0x17u, 0x13u, bp, 0u, 0u, 0u, 3u) || !compare() ||
        !upload(bp, 0u, 1u, 0u, 0u, 16u, 16u, 3u) ||
        !load(0x16u, 0x13u, bp, 0u, 0u, 0u, 5u) || !compare() ||
        !load(6u, 0x13u, bp, 0u, 0u, 0u, 1u) || !compare())
    {
        return false;
    }
    for (uint32_t cpsm : {0u, 2u, 0x0au})
    {
        for (uint32_t eight : {0u, 1u})
        {
            const uint32_t psm = eight ? 0x13u : 0x14u;
            const uint32_t entries = eight ? 256u : 16u;
            if (!upload(bp, cpsm, 1u, 0u, 0u, eight ? 16u : 8u,
                        eight ? 16u : 2u, cpsm + entries) ||
                !load(6u, psm, bp, cpsm, 0u, 3u, 1u) || !compare() ||
                !upload(bp, cpsm, 6u, 16u, 7u, entries, 1u, cpsm + entries + 1u) ||
                !reg(0x1cu, 6u | (1u << 6u) | (7u << 12u)) ||
                !load(7u, psm, bp, cpsm, 1u, 29u, 1u) || !compare())
            {
                return false;
            }
        }
    }
    std::puts("GS CPU/GPU CLUT snapshots, CLD/TEX2, CSM1/CSM2: PASS");
    return true;
}

bool compare_transfer_formats(ee::c_ee_webgpu_bridge& bridge, bool gpu_only = false)
{
    // A fresh zero-filled GPU VRAM/CLUT and CPU GS receive the exact
    // same accepted GIF events. Compare raw physical bytes, including
    // untouched lanes, rather than the rendered image or a checksum.
    using namespace ps2::gs;
    std::vector<uint32_t> zeros(kMemorySize / 4u, 0u);
    gpu::write_state(zeros, 1u, std::vector<uint32_t>(512u, 0u));
    ee::c_ee_gs_state gs{};
    gs.bind_committed_event_observer(&bridge,
        &ee::c_ee_webgpu_bridge::committed_gif_events);
    ee::c_ee_gs_state gpu_gs{};
    if (gpu_only)
    {
        gs.bind_committed_event_observer(nullptr, nullptr);
        gpu_gs.bind_committed_event_observer(&bridge,
            &ee::c_ee_webgpu_bridge::committed_gif_events);
        if (!gpu_gs.enable_gpu_authority(&bridge,
                &ee::c_ee_webgpu_bridge::read_vram, &ee::c_ee_webgpu_bridge::read_clut))
        {
            return false;
        }
    }
    std::vector<uint8_t> actual(kMemorySize, 0u);
    struct s_format
    {
        uint32_t m_psm;
        uint32_t m_bits;
    };
    constexpr s_format formats[] =
    {
        {0x00u, 32u}, {0x01u, 24u}, {0x02u, 16u}, {0x0au, 16u},
        {0x13u, 8u}, {0x14u, 4u}, {0x1bu, 8u}, {0x24u, 4u},
        {0x2cu, 4u}, {0x30u, 32u}, {0x31u, 24u},
        {0x32u, 16u}, {0x3au, 16u}
    };
    for (const auto& format : formats)
    {
        // Reuse a nonzero base to exercise preservation of previously
        // written lanes, cross GS pages, and wrap the 4 MiB address.
        constexpr uint32_t width = 137u;
        constexpr uint32_t height = 3u;
        constexpr uint32_t base = 0x3fffu;
        constexpr uint32_t bw = 4u;
        constexpr uint32_t x = 5u;
        constexpr uint32_t y = 31u;
        const uint32_t qwc = (width * height * format.m_bits + 127u) / 128u;
        std::vector<uint8_t> payload(qwc * 16u);
        uint32_t seed = 0x12345678u ^ format.m_psm;
        for (auto& byte : payload)
        {
            seed = seed * 1664525u + 1013904223u;
            byte = static_cast<uint8_t>(seed >> 24u);
        }
        const auto transfer = [&](ee::c_ee_gs_state& target)
        {
            return write_register(target, 0x50u, (uint64_t{base} << 32u) |
                    (uint64_t{bw} << 48u) | (uint64_t{format.m_psm} << 56u)) &&
                write_register(target, 0x51u, (uint64_t{x} << 32u) | (uint64_t{y} << 48u)) &&
                write_register(target, 0x52u, width | (uint64_t{height} << 32u)) &&
                write_register(target, 0x53u, 0u) &&
                write_image(target, payload.data(), 1u) &&
                write_image(target, payload.data() + 16u, qwc - 1u);
        };
        if (!transfer(gs) || (gpu_only && !transfer(gpu_gs)) ||
            !gpu::download_checked(actual.data()))
        {
            std::fprintf(stderr, "GS transfer/readback failed PSM=%02x\n", format.m_psm);
            return false;
        }
        if (gpu_only && (gpu_gs.vram() != actual ||
            gpu_gs.state().m_transfer_pixels_written != gs.state().m_transfer_pixels_written ||
            gpu_gs.state().m_transfer_pending_size != gs.state().m_transfer_pending_size))
        {
            std::fprintf(stderr, "GPU-only transfer cursor/readback mismatch PSM=%02x\n", format.m_psm);
            return false;
        }
        const auto& expected = gs.vram();
        const auto mismatch = std::mismatch(expected.begin(), expected.end(), actual.begin());
        if (mismatch.first != expected.end())
        {
            std::fprintf(stderr, "GS CPU/GPU transfer mismatch PSM=%02x offset=%zx CPU=%02x GPU=%02x\n",
                format.m_psm, static_cast<size_t>(mismatch.first - expected.begin()),
                static_cast<unsigned>(*mismatch.first), static_cast<unsigned>(*mismatch.second));
            return false;
        }
        std::printf("GS CPU/GPU transfer PSM=%02x: PASS\n", format.m_psm);
    }
    // Invalid requests must not touch the destination.
    const auto original = actual;
    return !gpu::download_checked(actual.data(), 1u, 4u) &&
           !gpu::download_checked(actual.data(), kMemorySize, 4u) &&
           !gpu::download_checked(nullptr) && actual == original;
}
}

bool test_gpu_only_transactions(ee::c_ee_webgpu_bridge& bridge)
{
    using namespace ps2::gs;
    gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
                     std::vector<uint32_t>(512u, 0u));
    ee::c_ee_gs_state cpu{}, gs{};
    gs.bind_committed_event_observer(&bridge,
        &ee::c_ee_webgpu_bridge::committed_gif_events);
    if (!gs.enable_gpu_authority(&bridge,
            &ee::c_ee_webgpu_bridge::read_vram, &ee::c_ee_webgpu_bridge::read_clut))
    {
        return false;
    }
    const auto reg = [&](uint32_t address, uint64_t value)
    {
        return write_register(cpu, address, value) && write_register(gs, address, value);
    };
    constexpr uint32_t bp = 0x200u;
    const uint64_t layout = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
    std::array<uint8_t, 32> bytes{};
    for (size_t i = 0u; i < bytes.size(); ++i)
    {
        bytes[i] = static_cast<uint8_t>(i + 1u);
    }
    if (!reg(0x50u, layout) || !reg(0x51u, 0u) ||
        !reg(0x52u, 8u | (uint64_t{1} << 32u)) || !reg(0x53u, 0u))
    {
        return false;
    }
    // A late invalid register must not submit the earlier IMAGE.
    ee::s_ee_gif_event events[2]{};
    events[0].m_type = ee::e_ee_gif_event_type::image;
    events[0].m_qwc = 1u;
    events[1].m_type = ee::e_ee_gif_event_type::packed;
    events[1].m_byte_offset = 16u;
    events[1].m_register = 0xeu;
    events[1].m_word1 = 0x61u; // FINISH remains unsupported
    if (gs.consume(events, 2u, bytes.data(), 2u) ||
        gs.state().m_transfer_pixels_written != 0u || gs.vram() != cpu.vram() ||
        !write_image(cpu, bytes.data(), 2u) || !write_image(gs, bytes.data(), 2u) ||
        gs.vram() != cpu.vram())
    {
        std::fprintf(stderr, "GPU-only IMAGE rollback/retry mismatch\n");
        return false;
    }
    // Overlapping local copy with reversed X reads a source snapshot.
    if (!reg(0x50u, layout | bp | (uint64_t{1} << 16u)) ||
        !reg(0x51u, (uint64_t{2} << 32u) | (uint64_t{1} << 59u)) ||
        !reg(0x52u, 6u | (uint64_t{1} << 32u)) ||
        !reg(0x53u, 2u) || gs.vram() != cpu.vram() ||
        gs.state().m_local_copy_pixels != cpu.state().m_local_copy_pixels)
    {
        std::fprintf(stderr, "GPU-only overlapping local copy mismatch\n");
        return false;
    }
    // A changed transfer layout is rejected before any new pixel commit.
    if (!write_register(gs, 0x50u, layout) ||
        !write_register(gs, 0x51u, 0u) ||
        !write_register(gs, 0x52u, 8u | (uint64_t{1} << 32u)) ||
        !write_register(gs, 0x53u, 0u) ||
        !write_register(gs, 0x51u, uint64_t{1} << 32u) ||
        write_image(gs, bytes.data(), 1u) ||
        gs.state().m_transfer_pixels_written != 0u || gs.vram() != cpu.vram())
    {
        std::fprintf(stderr, "GPU-only transfer mutation did not fail closed\n");
        return false;
    }
    std::puts("GPU-only transactional rejection, retry and overlapping local copy: PASS");
    return true;
}

// No GPU required for the packed ABI reference checks.
static bool test_ordered_tile_bins()
{
    ps2::gs::gpu::c_ordered_tile_bins bins{4u};
    bins.begin();
    bins.count_span(1, 1, 2); // Primitive 0
    bins.count_span(0, 0, 1); // Primitive 1, two spans
    bins.count_span(1, 2, 3);
    bins.count_span(1, 1, 2); // Primitive 2

    if (bins.tile_count() != 5u || bins.entry_count() != 8u ||
        bins.header_words() != 12u || bins.storage_words() != 16u)
    {
        return false;
    }
    std::vector<uint32_t> words(bins.storage_words(), 0xdeadbeefu);
    bins.write_headers(words.data());
    auto* list = words.data() + bins.header_words();
    bins.write_span(list, 1, 1, 2, 0u);
    bins.write_span(list, 0, 0, 1, 1u);
    bins.write_span(list, 1, 2, 3, 1u);
    bins.write_span(list, 1, 1, 2, 2u);
    const std::vector<uint32_t> expected{
        0x00010001u, 0u, 0x00010002u, 2u,
        0x00000000u, 5u, 0x00000001u, 6u,
        0x00010003u, 7u, 0u, 8u,
        0x00020000u, 0x00010000u, 0x00010002u, 0x00010001u
    };
    if (words != expected)
    {
        return false;
    }

    // Reuse a previously touched tile; odd entry count must zero padding.
    bins.begin();
    bins.count_span(1, 2, 2);
    words.assign(bins.storage_words(), 0xdeadbeefu);
    bins.write_headers(words.data());
    bins.write_span(words.data() + bins.header_words(), 1, 2, 2, 0x1234u);
    if (words != std::vector<uint32_t>{0x00010002u, 0u, 0u, 1u, 0x1234u})
    {
        return false;
    }

    bins.begin();
    words.assign(bins.storage_words(), 0xdeadbeefu);
    bins.write_headers(words.data());
    if (words != std::vector<uint32_t>{0u, 0u})
    {
        return false;
    }

    bins.reset_grid(2u);
    bins.begin();
    bins.count_span(1, 1, 1);
    words.assign(bins.storage_words(), 0xdeadbeefu);
    bins.write_headers(words.data());
    bins.write_span(words.data() + bins.header_words(), 1, 1, 1, 7u);
    return words == std::vector<uint32_t>{0x00010001u, 0u, 0u, 1u, 7u};
}

namespace
{
struct s_file_deleter
{
    void operator()(FILE* file) const noexcept
    {
        if (file != nullptr)
        {
            std::fclose(file);
        }
    }
};

using t_file = std::unique_ptr<FILE, s_file_deleter>;

bool make_capture_fixture(FILE* file)
{
    ee::c_ee_gs_capture_writer writer;
    if (!writer.begin(file))
    {
        return false;
    }
    std::array<ee::s_ee_gif_event, 5> events{};
    const auto reg = [&](size_t i, uint32_t address, uint64_t value)
    {
        events[i].m_type = ee::e_ee_gif_event_type::packed;
        events[i].m_register = 0xeu;
        events[i].m_word0 = value;
        events[i].m_word1 = address;
    };
    reg(0u, 0x50u, uint64_t{1} << 48u);
    reg(1u, 0x51u, 0u);
    reg(2u, 0x52u, 1u | (uint64_t{1} << 32u));
    reg(3u, 0x53u, 0u);
    events[4].m_type = ee::e_ee_gif_event_type::image;
    events[4].m_byte_offset = 16u;
    events[4].m_qwc = 1u;
    std::array<uint8_t, 32> bytes{};
    bytes[16] = 0x34u;
    bytes[17] = 0x56u;
    bytes[18] = 0x78u;
    bytes[19] = 0x80u;

    ee::s_ee_gs_display_registers display{};
    display.m_pmode = 1u;
    display.m_dispfb[0] = 1u << 9u;
    return writer.batch(events.data(), events.size(), bytes.data(), 2u) &&
        writer.boundary(ee::e_gs_capture_record::read_vram, ps2::gs::kMemorySize) &&
        writer.display(ee::e_gs_capture_record::scanout, display, 2u, 9u) &&
        writer.finish();
}

bool test_capture_codec()
{
    t_file file(std::tmpfile());
    if (!file || !make_capture_fixture(file.get()))
    {
        return false;
    }
    std::rewind(file.get());
    ee::c_ee_gs_capture_reader reader;
    ee::s_ee_gs_capture_record record;
    using type = ee::e_gs_capture_record;
    if (!reader.begin(file.get()) || !reader.next(record) ||
        record.m_type != type::batch || record.m_events.size() != 5u ||
        record.m_qwc != 2u || record.m_data.size() != 32u ||
        record.m_events[0].m_word0 != (uint64_t{1} << 48u) ||
        record.m_events[4].m_type != ee::e_ee_gif_event_type::image ||
        record.m_events[4].m_byte_offset != 16u ||
        record.m_events[4].m_qwc != 1u || record.m_data[16] != 0x34u ||
        !reader.next(record) || record.m_type != type::read_vram ||
        record.m_argument != ps2::gs::kMemorySize ||
        !reader.next(record) || record.m_type != type::scanout ||
        record.m_argument != 9u || record.m_crt_mode != 2u ||
        record.m_display.m_dispfb[0] != (1u << 9u) ||
        !reader.next(record) || record.m_type != type::end ||
        reader.next(record))
    {
        return false;
    }

    // A valid prefix without its terminator must never be accepted.
    t_file truncated(std::tmpfile());
    if (!truncated)
    {
        return false;
    }
    const auto& magic = ee::gs_capture::k_magic;
    if (std::fwrite(magic.data(), 1u, magic.size(), truncated.get()) != magic.size())
    {
        return false;
    }
    std::rewind(truncated.get());
    if (!reader.begin(truncated.get()) || reader.next(record))
    {
        return false;
    }

    // An oversized event count is rejected before allocating a vector.
    t_file oversized(std::tmpfile());
    if (!oversized ||
        std::fwrite(magic.data(), 1u, magic.size(), oversized.get()) != magic.size() ||
        !ee::gs_capture::write_scalar(oversized.get(), static_cast<uint32_t>(type::batch), 4u) ||
        !ee::gs_capture::write_scalar(oversized.get(), ee::gs_capture::k_max_events + 1u, 4u) ||
        !ee::gs_capture::write_scalar(oversized.get(), 0u, 4u))
    {
        return false;
    }
    std::rewind(oversized.get());
    if (!reader.begin(oversized.get()) || reader.next(record))
    {
        return false;
    }

    // Image bytes outside the owned batch are refused by the writer.
    t_file invalid(std::tmpfile());
    ee::c_ee_gs_capture_writer writer;
    ee::s_ee_gif_event event{};
    event.m_type = ee::e_ee_gif_event_type::image;
    event.m_qwc = 1u;
    return invalid && writer.begin(invalid.get()) &&
        !writer.batch(&event, 1u, nullptr, 0u) && !writer.finish();
}

uint64_t hash_bytes(const uint8_t* data, size_t size)
{
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0u; i < size; ++i)
    {
        hash = (hash ^ data[i]) * 1099511628211ull;
    }
    return hash;
}

bool replay_capture(FILE* file, ee::c_ee_webgpu_bridge& bridge)
{
    ee::c_ee_gs_capture_reader reader;
    ee::s_ee_gs_capture_record record;
    using type = ee::e_gs_capture_record;
    if (!reader.begin(file))
    {
        return false;
    }
    std::vector<uint8_t> vram(ps2::gs::kMemorySize);
    uint64_t ordinal = 0u;
    for (; reader.next(record); ++ordinal)
    {
        switch (record.m_type)
        {
        case type::batch:
            bridge.consume(record.m_events.data(), record.m_events.size(),
                record.m_data.data(), record.m_qwc);
            break;
        case type::read_vram:
        case type::end:
            if ((record.m_type == type::read_vram &&
                 record.m_argument != vram.size()) ||
                !ee::c_ee_webgpu_bridge::read_vram(&bridge, vram.data(), vram.size()))
            {
                return false;
            }
            std::printf("GS replay record=%llu %s vram=%016llx draws=%llu\n",
                static_cast<unsigned long long>(ordinal),
                record.m_type == type::end ? "end" : "read",
                static_cast<unsigned long long>(hash_bytes(vram.data(), vram.size())),
                static_cast<unsigned long long>(bridge.rendered_primitives()));
            if (record.m_type == type::end)
            {
                return true;
            }
            break;
        case type::read_clut:
        {
            std::array<uint32_t, 512> entries{};
            if (record.m_argument > entries.size() ||
                !ee::c_ee_webgpu_bridge::read_clut(&bridge, entries.data(),
                    static_cast<size_t>(record.m_argument)))
            {
                return false;
            }
            std::printf("GS replay record=%llu clut=%016llx\n",
                static_cast<unsigned long long>(ordinal),
                static_cast<unsigned long long>(hash_bytes(
                    reinterpret_cast<const uint8_t*>(entries.data()),
                    static_cast<size_t>(record.m_argument) * sizeof(uint32_t))));
            break;
        }
        case type::scanout:
        case type::display_readback:
        case type::frame_readback:
        {
            std::vector<uint32_t> pixels;
            uint32_t width = 0u, height = 0u;
            // Scanouts are replayed as headless display readbacks, not
            // synthetic guest VBlank events or host surface presentation.
            const bool ok = record.m_type == type::frame_readback ?
                bridge.readback_frame(record.m_argument, record.m_display,
                    record.m_crt_mode, pixels, width, height) :
                bridge.readback(record.m_display, record.m_crt_mode, pixels, width, height);
            if (!ok)
            {
                return false;
            }
            std::printf("GS replay record=%llu display=%ux%u field=%llu hash=%016llx\n",
                static_cast<unsigned long long>(ordinal), width, height,
                static_cast<unsigned long long>(record.m_argument),
                static_cast<unsigned long long>(hash_bytes(
                    reinterpret_cast<const uint8_t*>(pixels.data()),
                    pixels.size() * sizeof(uint32_t))));
            break;
        }
        }
    }
    return false; // Missing terminator, malformed record or failed read.
}

bool test_capture_replay(ee::c_ee_webgpu_bridge& bridge)
{
    t_file file(std::tmpfile());
    if (!file || !make_capture_fixture(file.get()))
    {
        return false;
    }
    std::rewind(file.get());
    std::vector<uint8_t> vram(ps2::gs::kMemorySize);
    return replay_capture(file.get(), bridge) &&
        ee::c_ee_webgpu_bridge::read_vram(&bridge, vram.data(), vram.size()) &&
        vram[0] == 0x34u && vram[1] == 0x56u &&
        vram[2] == 0x78u && vram[3] == 0x80u;
}
}

namespace
{
bool test_vram_block_mask()
{
    using namespace ps2::gs;
    using gpu::c_vram_block_mask;
    std::vector<uint32_t> tables;
    swizzle_tables(tables);
    struct s_format
    {
        uint32_t psm, pw, ph, offset, nibble;
    };
    constexpr s_format formats[] = {
        {PSMCT32, 64u, 32u, 0u, 0u},
        {PSMCT24, 64u, 32u, 0u, 0u},
        {PSMZ32, 64u, 32u, 2048u, 0u},
        {PSMZ24, 64u, 32u, 2048u, 0u},
        {PSMCT16, 64u, 64u, 4096u, 0u},
        {PSMCT16S, 64u, 64u, 8192u, 0u},
        {PSMZ16, 64u, 64u, 12288u, 0u},
        {PSMZ16S, 64u, 64u, 16384u, 0u},
        {PSMT8, 128u, 64u, 20480u, 0u},
        {PSMT4, 128u, 128u, 28672u, 1u},
        {PSMT8H, 64u, 32u, 0u, 0u},
        {PSMT4HL, 64u, 32u, 0u, 0u},
        {PSMT4HH, 64u, 32u, 0u, 0u}
    };

    // Exhaustive pixel-to-block reference over rectangles with partial
    // blocks, nonaligned base, narrow stride, and coordinate/VRAM wrap.
    for (const auto& f : formats)
    {
        for (uint32_t bp : {0u, 31u, 0x3fffu})
        {
            for (uint32_t bw : {0u, 1u, 5u})
            {
                for (uint32_t origin : {3u, 61u, 2039u})
                {
                    const uint32_t x0 = origin, y0 = origin;
                    const uint32_t x1 = x0 + 79u, y1 = y0 + 67u;
                    c_vram_block_mask actual;
                    if (!actual.add_upload_rect(tables, bp, bw, f.psm, x0, y0, x1, y1))
                    {
                        return false;
                    }
                    std::array<bool, c_vram_block_mask::k_blocks> expected{};
                    const auto stride = std::max(1u, bw * 64u / f.pw);
                    for (uint32_t y = y0; y <= y1; ++y)
                    {
                        for (uint32_t x = x0; x <= x1; ++x)
                        {
                            const auto sx = x & 2047u, sy = y & 2047u;
                            const auto page = sx / f.pw + sy / f.ph * stride;
                            const auto offset = tables[f.offset +
                                (sy % f.ph) * f.pw + sx % f.pw] >> f.nibble;
                            const auto address = (bp * 256u + page * 8192u + offset) &
                                (kMemorySize - 1u);
                            expected[address / 256u] = true;
                        }
                    }
                    for (uint32_t block = 0u; block < expected.size(); ++block)
                    {
                        if (actual.contains(block) != expected[block])
                        {
                            std::fprintf(stderr, "GS block mask mismatch PSM=%u block=%u\n",
                                f.psm, block);
                            return false;
                        }
                    }
                }
            }
        }
    }

    static_assert(c_vram_block_mask::texture_axis_max(4u, 3u, 0x020001ffu) == 1023u);
    static_assert(c_vram_block_mask::texture_axis_max(4u, 2u, 0x00200040u) == 64u);
    static_assert(c_vram_block_mask::texture_axis_max(4u, 0u, 0x03ff03ffu) == 15u);
    c_vram_block_mask first, second, alias, wrapped;
    return first.add_upload_rect(tables, 0u, 1u, PSMCT32, 0u, 0u, 0u, 0u) &&
        second.add_upload_rect(tables, 1u, 1u, PSMCT32, 0u, 0u, 0u, 0u) &&
        alias.add_upload_rect(tables, 0u, 1u, PSMCT32, 8u, 0u, 8u, 0u) &&
        wrapped.add_upload_rect(tables, 0x3fffu, 1u, PSMCT32, 8u, 0u, 8u, 0u) &&
        !first.intersects(second) && second.intersects(alias) &&
        first.intersects(wrapped) &&
        [&]()
        {
            first.merge(second);
            if (!first.intersects(alias) || !first.intersects(wrapped))
            {
                return false;
            }
            first.clear();
            return !first.intersects(alias) && !first.intersects(wrapped);
        }();
}

bool test_upload_block_order()
{
    using namespace ps2::gs;
    constexpr uint32_t bp = 0x3000u;
    const auto upload = [](uint32_t base, uint32_t x, uint8_t color)
    {
        State state{};
        state.bitbltbuf = (uint64_t{base} << 32u) | (uint64_t{1} << 48u);
        state.trxpos = uint64_t{x} << 32u;
        state.trxreg = 1u | (uint64_t{1} << 32u);
        std::array<uint8_t, 16> bytes{};
        bytes[0] = color;
        bytes[3] = 0x80u;
        gpu::image_begin(state);
        gpu::image_data(bytes.data(), bytes.size());
    };
    // Distinct base pointers can describe disjoint blocks or the same
    // physical block. Only the latter requires ordering.
    upload(bp, 0u, 0x11u);
    upload(bp + 1u, 0u, 0x22u);
    upload(bp, 8u, 0x33u);
    std::vector<uint8_t> vram(kMemorySize);
    return gpu::download_checked(vram.data()) &&
        vram[bp * 256u] == 0x11u &&
        vram[(bp + 1u) * 256u] == 0x33u;
}

bool test_upload_raster_dependencies()
{
    using namespace ps2::gs;
    // Separate GS pages from the other smoke fixtures. The explicit
    // framebuffer/depth targets use the GS's page-aligned base registers.
    constexpr uint32_t fb = 0x2800u, zb = 0x2900u, tex = 0x2a00u;
    const auto upload = [](uint32_t base, uint32_t color)
    {
        State state{};
        state.bitbltbuf = (uint64_t{base} << 32u) | (uint64_t{1} << 48u);
        state.trxreg = 1u | (uint64_t{1} << 32u);
        std::array<uint8_t, 16> bytes{};
        for (uint32_t i = 0u; i < 4u; ++i)
        {
            bytes[i] = static_cast<uint8_t>(color >> (i * 8u));
        }
        gpu::image_begin(state);
        gpu::image_data(bytes.data(), bytes.size());
    };
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].zbuf = zb / 32u;
    state.ctx[0].test = (1u << 16u) | (1u << 17u); // ZTE / ALWAYS
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex vertex{};
    vertex.x = 8u * 16u;
    vertex.r = 0x44u;
    vertex.a = 0x80u;
    vertex.z = 0x12345678u;
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    // PSMCT32 pixel (8,0) aliases physical block fb+1.
    upload(fb + 1u, 0x80000055u);
    // Depth format Z32 pixel (0,0) uses physical block zb+24.
    vertex.x = 0u;
    gpu::draw(state, &vertex, 1);
    upload(zb + 24u, 0x11223344u);
    std::vector<uint8_t> vram(kMemorySize);
    const auto word = [&](size_t offset)
    {
        return uint32_t{vram[offset]} | (uint32_t{vram[offset + 1u]} << 8u) |
            (uint32_t{vram[offset + 2u]} << 16u) | (uint32_t{vram[offset + 3u]} << 24u);
    };
    const bool first_read = gpu::download_checked(vram.data());
    const auto frame_word = word((fb + 1u) * 256u);
    const auto depth_word = word((zb + 24u) * 256u);
    if (!first_read || frame_word != 0x80000055u || depth_word != 0x11223344u)
    {
        std::fprintf(stderr,
            "GS upload after raster: read=%u frame=%08x expected=80000055 depth=%08x expected=11223344\n",
            first_read ? 1u : 0u, frame_word, depth_word);
        return false;
    }

    // A pending textured draw must see the old upload, not a later one.
    // Keep the second draw in the same GS setup and at a different pixel.
    upload(tex, 0x80000066u);
    state.prim = (1u << 4u) | (1u << 8u); // TME / FST point
    state.ctx[0].test = 0u;
    state.ctx[0].tex0 = tex | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u); // TCC / DECAL
    vertex.x = 0u;
    vertex.y = 0u;
    vertex.u = vertex.v = 0u;
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    upload(tex, 0x80000077u);
    vertex.x = 16u;
    gpu::draw(state, &vertex, 1);
    const bool second_read = gpu::download_checked(vram.data());
    const auto old_sample = word(fb * 256u);
    const auto new_sample = word(fb * 256u + 4u);
    const bool ok = second_read && old_sample == 0x80000066u &&
        new_sample == 0x80000077u;
    if (!ok)
    {
        std::fprintf(stderr,
            "GS raster across texture upload: read=%u old=%08x expected=80000066 new=%08x expected=80000077 texture=%08x\n",
            second_read ? 1u : 0u, old_sample, new_sample, word(tex * 256u));
    }
    ++g_setup_generation;
    return ok;
}

bool test_block_feedback()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x2600u;
    constexpr uint32_t tex = fb + 1u;
    // Texture and render target share a legacy page range but not
    // physical blocks. The two draws must produce the same pixels in
    // both modes; the physical proof must bypass both range candidates.
    State image{};
    image.bitbltbuf = (uint64_t{tex} << 32u) | (uint64_t{1} << 48u);
    image.trxreg = 1u | (uint64_t{1} << 32u);
    const std::array<uint8_t, 16> bytes{0x5au, 0u, 0u, 0x80u};
    gpu::image_begin(image);
    gpu::image_data(bytes.data(), bytes.size());
    gpu::flush();

    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex vertex{};
    vertex.r = 0x31u;
    vertex.a = 0x80u;
    const auto before = gpu::block_feedback_stats();
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].tex0 = tex | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
    vertex.x = 16u;
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    std::vector<uint8_t> vram(kMemorySize);
    if (!gpu::download_checked(vram.data()) ||
        vram[fb * 256u] != 0x31u || vram[fb * 256u + 4u] != 0x5au)
    {
        return false;
    }
    const auto after = gpu::block_feedback_stats();
    const char* pilot = std::getenv("PS2_GS_BLOCK_FEEDBACK_HAZARDS");
    if (pilot != nullptr && std::strcmp(pilot, "1") == 0 &&
        (after.m_draw_candidates_skipped <= before.m_draw_candidates_skipped ||
         after.m_snapshot_candidates_skipped <= before.m_snapshot_candidates_skipped))
    {
        std::fprintf(stderr, "GS physical disjointness path was not exercised\n");
        return false;
    }

    // A genuine framebuffer dependency must still flush after TEXFLUSH.
    state.prim = 0u;
    vertex.x = 0u;
    vertex.r = 0x6bu;
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    gpu::texflush();
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].tex0 = fb | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
    vertex.x = 16u;
    ++g_setup_generation;
    gpu::draw(state, &vertex, 1);
    const bool ok = gpu::download_checked(vram.data()) &&
        vram[fb * 256u] == 0x6bu && vram[fb * 256u + 4u] == 0x6bu;
    const auto final = gpu::block_feedback_stats();
    ++g_setup_generation;
    return ok && final.m_draw_candidates_skipped == after.m_draw_candidates_skipped &&
        final.m_snapshot_candidates_skipped == after.m_snapshot_candidates_skipped;
}

bool test_gpu_binning()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x2400u;
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex vertex{};
    vertex.a = 0x80u;
    ++g_setup_generation;
    const auto before = gpu::gpu_binning_dispatches();
    const auto indirect_before = gpu::gpu_indirect_dispatches();
    const auto coarse_before = gpu::gpu_coarse_binning_dispatches();
    const auto compact_before = gpu::gpu_parallel_compaction_dispatches();
    const auto subgroup_before = gpu::gpu_subgroup_compactions();
    const auto subgroup_coarse_before = gpu::gpu_subgroup_coarse_dispatches();
    const auto subgroup_fine_before = gpu::gpu_subgroup_fine_dispatches();
    for (uint32_t i = 0u; i < 64u; ++i)
    {
        vertex.x = (i & 1u) ? 48u * 16u : 0u;
        vertex.r = static_cast<uint8_t>(i + 1u);
        gpu::draw(state, &vertex, 1);
    }
    std::vector<uint32_t> pixels;
    uint32_t width = 0u, height = 0u;
    const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 64u, 16u, false};
    if (!gpu::display(source, pixels, width, height) ||
        width != 64u || height != 16u || pixels.size() != 1024u ||
        (pixels[0] & 0xffu) != 63u ||
        (pixels[48] & 0xffu) != 64u ||
        (pixels[24] & 0xffffffu) != 0u)
    {
        return false;
    }
    const auto after = gpu::gpu_binning_dispatches();
    const char* pilot = std::getenv("PS2_GS_GPU_BINNING");
    if (pilot != nullptr && std::strcmp(pilot, "1") == 0 && after != before + 1u)
    {
        std::fprintf(stderr, "GS bounded GPU binning path not exercised\n");
        return false;
    }

    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const char* indirect = std::getenv("PS2_GS_GPU_INDIRECT");
    const bool indirect_enabled = indirect != nullptr && std::strcmp(indirect, "1") == 0;
    const char* hierarchical = std::getenv("PS2_GS_GPU_HIERARCHICAL");
    const bool hierarchical_enabled = hierarchical != nullptr && std::strcmp(hierarchical, "1") == 0;
    if (gpu::gpu_coarse_binning_dispatches() != coarse_before + (hierarchical_enabled ? 1u : 0u) ||
        gpu::gpu_parallel_compaction_dispatches() != compact_before + (hierarchical_enabled ? 1u : 0u))
    {
        std::fprintf(stderr, "GS hierarchical binning path mismatch\n");
        return false;
    }
    if (gpu::gpu_indirect_dispatches() != indirect_before + (indirect_enabled ? 1u : 0u))
    {
        std::fprintf(stderr, "GS indirect raster path mismatch\n");
        return false;
    }
    const char* subgroup = std::getenv("PS2_GS_SUBGROUP_COMPACT");
    const bool requested = subgroup != nullptr && std::strcmp(subgroup, "1") == 0;
    const bool subgroup_active = gpu::subgroup_compaction_active();
    if ((!requested && subgroup_active) ||
        (std::getenv("PS2_GS_REQUIRE_SUBGROUP_COMPACT") != nullptr && !subgroup_active) ||
        gpu::gpu_subgroup_compactions() != subgroup_before + (subgroup_active ? 1u : 0u))
    {
        std::fprintf(stderr, "GS subgroup compaction admission mismatch\n");
        return false;
    }
    const char* coarse_pilot = std::getenv("PS2_GS_SUBGROUP_COARSE");
    const bool coarse_requested = coarse_pilot != nullptr && std::strcmp(coarse_pilot, "1") == 0;
    const bool subgroup_coarse_active = gpu::subgroup_coarse_active();
    if ((!coarse_requested && subgroup_coarse_active) ||
        (std::getenv("PS2_GS_REQUIRE_SUBGROUP_COARSE") != nullptr && !subgroup_coarse_active) ||
        gpu::gpu_subgroup_coarse_dispatches() !=
            subgroup_coarse_before + (subgroup_coarse_active ? 1u : 0u))
    {
        std::fprintf(stderr, "GS subgroup coarse admission mismatch\n");
        return false;
    }
    const char* fine_pilot = std::getenv("PS2_GS_SUBGROUP_FINE");
    const bool fine_requested = fine_pilot != nullptr && std::strcmp(fine_pilot, "1") == 0;
    const bool fine_active = gpu::subgroup_fine_active();
    if ((!fine_requested && fine_active) ||
        (std::getenv("PS2_GS_REQUIRE_SUBGROUP_FINE") != nullptr && !fine_active) ||
        gpu::gpu_subgroup_fine_dispatches() != subgroup_fine_before + (fine_active ? 1u : 0u))
    {
        std::fprintf(stderr, "GS subgroup fine admission mismatch\n");
        return false;
    }
    std::vector<std::vector<uint32_t>> fine_lists;
    std::vector<std::vector<uint32_t>> expected_lists(4u);
    for (uint32_t i = 0u; i < 64u; ++i)
    {
        expected_lists[(i & 1u) ? 3u : 0u].push_back(i);
    }
    if (enabled && (!gpu::read_gpu_bin_lists(fine_lists) || fine_lists != expected_lists))
    {
        std::fprintf(stderr, "GS exact fine primitive list mismatch\n");
        return false;
    }
    std::vector<uint32_t> coarse_flags;
    if (hierarchical_enabled && (!gpu::read_gpu_coarse_flags(coarse_flags) ||
            coarse_flags != std::vector<uint32_t>{1u}))
    {
        std::fprintf(stderr, "GS coarse single group flag mismatch\n");
        return false;
    }
    std::vector<uint32_t> active;
    if (indirect_enabled && (!gpu::read_gpu_active_tiles(active) ||
            active != std::vector<uint32_t>{0u, 3u}))
    {
        std::fprintf(stderr, "GS ordered compacted active tile map mismatch\n");
        return false;
    }
    // Partial final chunk, full eight chunks, then CPU fallback. Sparse
    // and dense hit patterns preserve order across chunk boundaries.
    auto last_dispatches = after;
    for (const uint32_t count : {65u, 511u, 512u, 513u})
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            vertex.x = i % 3u == 0u ? 48u * 16u : 0u;
            vertex.r = static_cast<uint8_t>((i % 251u) + 1u);
            gpu::draw(state, &vertex, 1);
        }
        const uint32_t right = (count - 1u) / 3u * 3u;
        const uint32_t left = count - 1u - ((count - 1u) % 3u == 0u ? 1u : 0u);
        if (!gpu::display(source, pixels, width, height) ||
            (pixels[0] & 0xffu) != left % 251u + 1u ||
            (pixels[48] & 0xffu) != right % 251u + 1u ||
            (pixels[24] & 0xffffffu) != 0u)
        {
            return false;
        }
        const auto expected = last_dispatches + (enabled && count <= 512u ? 1u : 0u);
        if (gpu::gpu_binning_dispatches() != expected)
        {
            std::fprintf(stderr, "GS GPU binning chunk/fallback mismatch count=%u\n", count);
            return false;
        }
        if (enabled && count <= 512u)
        {
            expected_lists.assign(4u, {});
            for (uint32_t i = 0u; i < count; ++i)
            {
                expected_lists[i % 3u == 0u ? 3u : 0u].push_back(i);
            }
            if (!gpu::read_gpu_bin_lists(fine_lists) || fine_lists != expected_lists)
            {
                std::fprintf(stderr, "GS exact fine primitive list mismatch count=%u\n", count);
                return false;
            }
        }
        if (indirect_enabled && count <= 512u &&
            (!gpu::read_gpu_active_tiles(active) || active != std::vector<uint32_t>{0u, 3u}))
        {
            return false;
        }
        last_dispatches = expected;
    }

    // A 32x32 candidate rectangle fits with two primitives but not 512:
    // the variable-stride worst-case storage budget must trigger fallback.
    state.ctx[0].frame = (fb / 32u) | (uint64_t{8} << 16u);
    state.ctx[0].scissor = (uint64_t{511} << 16u) | (uint64_t{511} << 48u);
    ++g_setup_generation;
    const gpu::DisplaySource wide{fb, 8u, PSMCT32, 0u, 0u, 64u, 16u, false};
    for (const uint32_t count : {2u, 512u})
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            vertex.x = (i & 1u) ? 496u * 16u : 0u;
            vertex.y = vertex.x;
            vertex.r = static_cast<uint8_t>(i % 251u + 1u);
            gpu::draw(state, &vertex, 1);
        }
        if (!gpu::display(wide, pixels, width, height) ||
            (pixels[0] & 0xffu) != (count - 2u) % 251u + 1u)
        {
            return false;
        }
        const auto expected = last_dispatches + (enabled && count == 2u ? 1u : 0u);
        if (gpu::gpu_binning_dispatches() != expected)
        {
            std::fprintf(stderr, "GS GPU binning storage-budget mismatch count=%u\n", count);
            return false;
        }
        if (indirect_enabled && count == 2u &&
            (!gpu::read_gpu_active_tiles(active) || active != std::vector<uint32_t>{0u, 1023u}))
        {
            std::fprintf(stderr, "GS full-width active tile compaction mismatch\n");
            return false;
        }
        last_dispatches = expected;
    }
    // Distinct coarse groups see disjoint primitive chunks, including a
    // partial tail. The 32 candidate tiles span two compaction lanes.
    const auto coarse_chunks_before = gpu::gpu_coarse_binning_dispatches();
    const auto subgroup_chunks_before = gpu::gpu_subgroup_coarse_dispatches();
    const auto compact_chunks_before = gpu::gpu_parallel_compaction_dispatches();
    const auto bin_chunks_before = gpu::gpu_binning_dispatches();
    for (uint32_t i = 0u; i < 130u; ++i)
    {
        vertex.x = (i < 64u ? 0u : i < 128u ? 496u : 256u) * 16u;
        vertex.y = 0u;
        vertex.r = static_cast<uint8_t>(i + 1u);
        gpu::draw(state, &vertex, 1);
    }
    const gpu::DisplaySource coarse_source{fb, 8u, PSMCT32, 0u, 0u, 512u, 16u, false};
    if (!gpu::display(coarse_source, pixels, width, height) ||
        width != 512u || height != 16u ||
        (pixels[0] & 0xffu) != 64u ||
        (pixels[496] & 0xffu) != 128u ||
        (pixels[256] & 0xffu) != 130u ||
        (pixels[128] & 0xffffffu) != 0u ||
        gpu::gpu_binning_dispatches() != bin_chunks_before + (enabled ? 1u : 0u) ||
        gpu::gpu_coarse_binning_dispatches() != coarse_chunks_before + (hierarchical_enabled ? 1u : 0u) ||
        gpu::gpu_parallel_compaction_dispatches() != compact_chunks_before + (hierarchical_enabled ? 1u : 0u))
    {
        std::fprintf(stderr, "GS coarse chunk rejection/compaction mismatch\n");
        return false;
    }
    if (enabled)
    {
        expected_lists.assign(32u, {});
        for (uint32_t i = 0u; i < 130u; ++i)
        {
            expected_lists[i < 64u ? 0u : i < 128u ? 31u : 16u].push_back(i);
        }
        if (!gpu::read_gpu_bin_lists(fine_lists) || fine_lists != expected_lists)
        {
            std::fprintf(stderr, "GS exact fine primitive lists across coarse chunks mismatch\n");
            return false;
        }
    }
    if (hierarchical_enabled)
    {
        // Eight coarse groups, three chunks, group-major layout.
        // Only groups 0, 7, and 4 are touched by chunks 0, 1, and 2.
        std::vector<uint32_t> expected_flags(24u, 0u);
        expected_flags[0u] = 1u;
        expected_flags[7u * 3u + 1u] = 1u;
        expected_flags[4u * 3u + 2u] = 1u;
        if (!gpu::read_gpu_coarse_flags(coarse_flags) ||
            coarse_flags != expected_flags ||
            gpu::gpu_subgroup_coarse_dispatches() !=
                subgroup_chunks_before + (subgroup_coarse_active ? 1u : 0u))
        {
            std::fprintf(stderr, "GS ordered coarse group/chunk flags mismatch\n");
            return false;
        }
    }
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);

    // Two batches in the same queue submission reuse the same compact
    // list and indirect buffer. Each must see its own dispatch arguments.
    constexpr uint32_t second_fb = fb + 0x80u;
    const auto indirect_pair_before = gpu::gpu_indirect_dispatches();
    const auto bin_pair_before = gpu::gpu_binning_dispatches();
    ++g_setup_generation;
    vertex.x = 0u;
    vertex.y = 0u;
    vertex.r = 0x91u;
    gpu::draw(state, &vertex, 1);
    state.ctx[0].frame = (second_fb / 32u) | (uint64_t{1} << 16u);
    ++g_setup_generation;
    vertex.r = 0x92u;
    gpu::draw(state, &vertex, 1);
    vertex.x = 48u * 16u;
    vertex.r = 0x93u;
    gpu::draw(state, &vertex, 1);
    gpu::flush();
    const gpu::DisplaySource second_source{second_fb, 1u, PSMCT32, 0u, 0u, 64u, 16u, false};
    if (!gpu::display(source, pixels, width, height) ||
        (pixels[0] & 0xffu) != 0x91u ||
        !gpu::display(second_source, pixels, width, height) ||
        (pixels[0] & 0xffu) != 0x92u || (pixels[48] & 0xffu) != 0x93u ||
        gpu::gpu_binning_dispatches() != bin_pair_before + (enabled ? 2u : 0u) ||
        gpu::gpu_indirect_dispatches() != indirect_pair_before + (indirect_enabled ? 2u : 0u))
    {
        return false;
    }
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);

    // The bounding-box binning pilot may include extra triangle tiles;
    // the original raster coverage test must reject uncovered pixels.
    state.prim = 3u;
    ++g_setup_generation;
    std::array<Vertex, 3> tri{};
    tri[0].x = 0u; tri[0].y = 0u;
    tri[1].x = 32u * 16u; tri[1].y = 0u;
    tri[2].x = 0u; tri[2].y = 16u * 16u;
    for (auto& v : tri)
    {
        v.r = 0x45u;
        v.a = 0x80u;
    }
    gpu::draw(state, tri.data(), 3);
    const bool ok = gpu::display(source, pixels, width, height) &&
        (pixels[2u + 2u * 64u] & 0xffu) == 0x45u &&
        (pixels[31u + 15u * 64u] & 0xffffffu) == 0u;
    ++g_setup_generation;
    return ok;
}

bool test_gpu_triangle_setup()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x2000u, zb = 0x2100u;
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.prim = 3u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].zbuf = zb / 32u;
    state.ctx[0].test = (1u << 16u) | (1u << 17u); // ZTE / ALWAYS
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    std::array<Vertex, 3> tri{};
    tri[1].x = 8u * 16u;
    tri[2].y = 8u * 16u;
    tri[0].z = 0x80000000u;
    tri[1].z = 0xffffffffu;
    tri[2].z = 0u;
    for (auto& v : tri)
    {
        v.r = 0x55u;
        v.a = 0x80u;
    }
    const char* pilot = std::getenv("PS2_GS_GPU_TRIANGLE_SETUP");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto before = gpu::gpu_triangle_setup_dispatches();
    ++g_setup_generation;
    gpu::draw(state, tri.data(), 3);
    // A degenerate triangle must not create an additional primitive.
    const std::array<Vertex, 3> degenerate{tri[0], tri[0], tri[0]};
    gpu::draw(state, degenerate.data(), 3);
    // Reverse winding, including the order of signed depth deltas.
    std::swap(tri[1], tri[2]);
    for (auto& v : tri)
    {
        v.x += 16u * 16u;
    }
    gpu::draw(state, tri.data(), 3);
    std::vector<uint8_t> vram(kMemorySize);
    std::vector<uint32_t> tables;
    swizzle_tables(tables);
    const auto read = [&](uint32_t base, uint32_t table, uint32_t x, uint32_t y)
    {
        uint32_t value = 0u;
        std::memcpy(&value, vram.data() + base * 256u +
            tables[table + y * 64u + x], sizeof(value));
        return value;
    };
    if (!gpu::download_checked(vram.data()) ||
        gpu::gpu_triangle_setup_dispatches() != before + (enabled ? 1u : 0u))
    {
        return false;
    }
    for (const uint32_t x : {0u, 16u})
    {
        // Exact barycentrics at (2,1) are 5/8, 1/4, 1/8.
        // Both large signed deltas round to +/-2^31 before interpolation.
        if (read(fb, 0u, x + 2u, 1u) != 0x80000055u ||
            read(zb, 2048u, x + 2u, 1u) != 0x90000000u ||
            read(fb, 0u, x, 0u) != 0x80000055u ||
            read(fb, 0u, x + 4u, 4u) != 0u)
        {
            std::fprintf(stderr, "GS triangle winding/depth/edge mismatch\n");
            return false;
        }
    }

    // Exceed the deferred setup budget: CPU finalizes every record before
    // upload, with exactly the same raster result and no setup dispatch.
    const auto after = gpu::gpu_triangle_setup_dispatches();
    for (auto& v : tri)
    {
        v.r = 0x66u;
    }
    for (uint32_t i = 0u; i < 513u; ++i)
    {
        gpu::draw(state, tri.data(), 3);
    }
    const bool ok = gpu::download_checked(vram.data()) &&
        gpu::gpu_triangle_setup_dispatches() == after &&
        read(fb, 0u, 18u, 1u) == 0x80000066u &&
        read(zb, 2048u, 18u, 1u) == 0x90000000u;
    ++g_setup_generation;
    return ok;
}

bool test_gpu_triangle_cull()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x1e00u;
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.prim = 3u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    const char* pilot = std::getenv("PS2_GS_GPU_TRIANGLE_CULL");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    std::array<Vertex, 3> tri{};
    tri[1].x = 64u * 16u;
    tri[2].y = 64u * 16u;
    for (auto& v : tri)
    {
        v.r = 0x49u;
        v.a = 0x80u;
    }
    std::vector<uint32_t> pixels, counts;
    uint32_t width = 0u, height = 0u;
    const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 64u, 64u, false};
    for (uint32_t winding = 0u; winding < 2u; ++winding)
    {
        ++g_setup_generation;
        gpu::draw(state, tri.data(), 3);
        if (!gpu::display(source, pixels, width, height) ||
            width != 64u || height != 64u ||
            (pixels[2u + 2u * 64u] & 0xffu) != 0x49u ||
            (pixels[63u + 63u * 64u] & 0xffffffu) != 0u)
        {
            return false;
        }
        if (enabled)
        {
            // 4x4 tiles: reject exactly the three whose nearest corner
            // is strictly outside x+y=64; keep the tile touching the edge.
            if (!gpu::read_gpu_bin_counts(counts) || counts.size() != 16u)
            {
                return false;
            }
            for (uint32_t i = 0u; i < counts.size(); ++i)
            {
                const uint32_t expected = i % 4u + i / 4u <= 4u ? 1u : 0u;
                if (counts[i] != expected)
                {
                    std::fprintf(stderr, "GS triangle cull tile %u expected=%u actual=%u\n",
                        i, expected, counts[i]);
                    return false;
                }
            }
        }
        std::swap(tri[1], tri[2]);
    }
    // Shift XYOFFSET so the original triangle has negative X/Y.
    // The bounded edge path must retain every bounding-box candidate.
    state.ctx[0].xyoffset = uint64_t{16} | (uint64_t{16} << 32u);
    ++g_setup_generation;
    gpu::draw(state, tri.data(), 3);
    if (!gpu::display(source, pixels, width, height))
    {
        return false;
    }
    if (enabled)
    {
        if (!gpu::read_gpu_bin_counts(counts) || counts.size() != 16u)
        {
            return false;
        }
        for (const auto count : counts)
        {
            if (count != 1u)
            {
                return false;
            }
        }
    }
    ++g_setup_generation;
    return true;
}

bool test_register_resident_raster()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x1c00u, zb = 0x1d00u;
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].zbuf = zb / 32u;
    state.ctx[0].test = (1u << 16u) | (1u << 17u); // ZTE / ALWAYS
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex v{};
    v.r = 10u;
    v.g = 0x22u;
    v.a = 0x80u;
    v.z = 100u;
    const char* pilot = std::getenv("PS2_GS_RASTER_RESIDENT");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto before = gpu::register_resident_batches();
    ++g_setup_generation;
    gpu::draw(state, &v, 1);

    // Reuse the same destination across setup changes. First reject
    // a smaller Z, then blend with the stored colour and preserve G.
    state.prim = 1u << 6u;
    state.ctx[0].frame |= uint64_t{0x0000ff00u} << 32u;
    state.ctx[0].alpha = uint64_t{0x68u} | (uint64_t{128u} << 32u);
    state.ctx[0].test = (1u << 16u) | (3u << 17u) | (1u << 14u) | (1u << 15u);
    ++g_setup_generation;
    v.r = 100u;
    v.g = 0x10u;
    v.a = 0x40u;
    v.z = 90u;
    gpu::draw(state, &v, 1);
    v.r = 20u;
    v.z = 110u;
    gpu::draw(state, &v, 1);
    // DATE must now reject this primitive: the resident alpha is 0x40.
    v.r = 100u;
    v.z = 120u;
    gpu::draw(state, &v, 1);

    std::vector<uint8_t> vram(kMemorySize);
    std::vector<uint32_t> tables;
    swizzle_tables(tables);
    const auto read = [&](uint32_t base, uint32_t table)
    {
        uint32_t value = 0u;
        std::memcpy(&value, vram.data() + base * 256u + tables[table], sizeof(value));
        return value;
    };
    if (!gpu::download_checked(vram.data()) ||
        read(fb, 0u) != 0x4000221eu || read(zb, 2048u) != 110u ||
        gpu::register_resident_batches() != before + (enabled ? 1u : 0u))
    {
        std::fprintf(stderr, "GS resident blend/mask/DATE/Z mismatch fb=%08x z=%u\n",
            read(fb, 0u), read(zb, 2048u));
        return false;
    }

    // Unsupported ownership cases must use ordinary immediate stores.
    const auto after = gpu::register_resident_batches();
    state.prim = 0u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].zbuf = fb / 32u;
    state.ctx[0].test = (1u << 16u) | (1u << 17u);
    ++g_setup_generation;
    gpu::draw(state, &v, 1);
    gpu::draw(state, &v, 1);
    gpu::flush();
    state.ctx[0].frame |= uint64_t{PSMCT16} << 24u;
    state.ctx[0].test = 0u;
    ++g_setup_generation;
    gpu::draw(state, &v, 1);
    gpu::draw(state, &v, 1);
    gpu::flush();
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{127} << 16u) | (uint64_t{63} << 48u);
    ++g_setup_generation;
    gpu::draw(state, &v, 1);
    v.x = 64u * 16u;
    gpu::draw(state, &v, 1);
    gpu::flush();
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].tex0 = fb | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
    ++g_setup_generation;
    v.x = 0u;
    gpu::draw(state, &v, 1);
    gpu::draw(state, &v, 1);
    gpu::flush();
    ++g_setup_generation;
    return gpu::register_resident_batches() == after;
}

bool test_textured_resident_raster()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x1800u, tex = 0x1900u, zb = 0x1a00u;
    const char* pilot = std::getenv("PS2_GS_RASTER_RESIDENT_TEXTURED");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto upload = [](uint32_t bp, uint8_t red)
    {
        State image{};
        image.bitbltbuf = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
        image.trxreg = 1u | (uint64_t{1} << 32u);
        const std::array<uint8_t, 16> bytes{red, 0u, 0u, 0x80u};
        gpu::image_begin(image);
        gpu::image_data(bytes.data(), bytes.size());
        gpu::flush();
    };
    upload(tex, 0x20u);
    upload(tex + 1u, 0x60u);
    upload(fb + 1u, 0x35u);
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].zbuf = zb / 32u;
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    const auto texture = [&](uint32_t bp)
    {
        state.prim = (1u << 4u) | (1u << 8u);
        state.ctx[0].tex0 = bp | (uint64_t{1} << 14u) |
            (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
        ++g_setup_generation;
    };
    Vertex v{};
    v.a = 0x80u;
    const auto before = gpu::register_resident_textured_batches();
    texture(tex);
    gpu::draw(state, &v, 1);
    texture(tex + 1u);
    state.prim |= 1u << 6u;
    state.ctx[0].alpha = uint64_t{0x68u} | (uint64_t{128u} << 32u);
    gpu::draw(state, &v, 1);
    std::vector<uint8_t> vram(kMemorySize);
    if (!gpu::download_checked(vram.data()) || vram[fb * 256u] != 0x80u ||
        gpu::register_resident_textured_batches() != before + (enabled ? 1u : 0u))
    {
        std::fprintf(stderr, "GS disjoint textured resident blend mismatch\n");
        return false;
    }

    // Same legacy page, different physical blocks. Draw the textured
    // primitive first so admission is independent of feedback-flush flags.
    texture(fb + 1u);
    gpu::draw(state, &v, 1);
    state.prim = 1u << 6u;
    ++g_setup_generation;
    v.r = 0x10u;
    gpu::draw(state, &v, 1);
    if (!gpu::download_checked(vram.data()) || vram[fb * 256u] != 0x45u ||
        gpu::register_resident_textured_batches() != before + (enabled ? 2u : 0u))
    {
        std::fprintf(stderr, "GS same-page disjoint textured resident mismatch\n");
        return false;
    }

    // The texture reads the exact framebuffer word subsequently written
    // by the untextured primitive in the same batch. It must fail closed.
    const auto after = gpu::register_resident_textured_batches();
    texture(fb);
    v.x = 16u;
    gpu::draw(state, &v, 1);
    state.prim = 0u;
    ++g_setup_generation;
    v.x = 0u;
    v.r = 0x77u;
    gpu::draw(state, &v, 1);
    if (!gpu::download_checked(vram.data()) ||
        vram[fb * 256u] != 0x77u || vram[fb * 256u + 4u] != 0x45u ||
        gpu::register_resident_textured_batches() != after)
    {
        std::fprintf(stderr, "GS textured resident framebuffer alias fallback mismatch\n");
        return false;
    }

    // PSMZ32's first swizzle block is 24. A colour texture at that
    // physical block aliases the depth destination even with Z masked.
    upload(zb + 24u, 0x53u);
    state.ctx[0].zbuf = (zb / 32u) | (uint64_t{1} << 32u);
    state.ctx[0].test = (1u << 16u) | (1u << 17u);
    texture(zb + 24u);
    gpu::draw(state, &v, 1);
    state.prim = 0u;
    ++g_setup_generation;
    gpu::draw(state, &v, 1);
    gpu::flush();
    ++g_setup_generation;
    return gpu::register_resident_textured_batches() == after;
}

bool test_persistent_decode()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x1400u, tex = 0x1500u;
    const char* pilot = std::getenv("PS2_GS_PERSISTENT_DECODE");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto upload = [](uint32_t bp, uint8_t red)
    {
        State image{};
        image.bitbltbuf = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
        image.trxreg = 1u | (uint64_t{1} << 32u);
        const std::array<uint8_t, 16> bytes{red, 0u, 0u, 0x80u};
        gpu::image_begin(image);
        gpu::image_data(bytes.data(), bytes.size());
        gpu::flush();
    };
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    state.ctx[0].tex0 = tex | (uint64_t{1} << 14u) |
        (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
    Vertex v{};
    v.a = 0x80u;
    const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 1u, 1u, false};
    std::vector<uint32_t> pixels;
    uint32_t width = 0u, height = 0u;
    const auto draw_batch = [&](uint8_t red)
    {
        ++g_setup_generation;
        for (uint32_t i = 0u; i < 65u; ++i)
        {
            gpu::draw(state, &v, 1);
        }
        return gpu::display(source, pixels, width, height) &&
            pixels.size() == 1u && (pixels[0] & 0xffu) == red;
    };
    gpu::texflush();
    upload(tex, 0x21u);
    const auto before = gpu::persistent_decode_stats();
    if (!draw_batch(0x21u) || !draw_batch(0x21u))
    {
        return false;
    }
    // A write in another physical block of the same legacy page does
    // not invalidate the cached one-texel image.
    upload(tex + 1u, 0x91u);
    if (!draw_batch(0x21u))
    {
        return false;
    }
    auto stats = gpu::persistent_decode_stats();
    if (stats.m_misses != before.m_misses + (enabled ? 1u : 0u) ||
        stats.m_hits != before.m_hits + (enabled ? 2u : 0u) ||
        stats.m_invalidations != before.m_invalidations)
    {
        std::fprintf(stderr, "GS persistent decode reuse mismatch\n");
        return false;
    }
    upload(tex, 0x42u);
    if (!draw_batch(0x42u))
    {
        return false;
    }
    gpu::texflush();
    if (!draw_batch(0x42u))
    {
        return false;
    }
    // Rendering to the source invalidates the decoded texture too.
    state.prim = 0u;
    state.ctx[0].frame = (tex / 32u) | (uint64_t{1} << 16u);
    ++g_setup_generation;
    v.r = 0x63u;
    gpu::draw(state, &v, 1);
    gpu::flush();
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    if (!draw_batch(0x63u))
    {
        return false;
    }
    // The original pilot invalidates everything; CLUT-aware mode
    // preserves direct-colour entries across unrelated palette loads.
    const char* clut_pilot = std::getenv("PS2_GS_PERSISTENT_CLUT");
    const bool clut_enabled = clut_pilot != nullptr && std::strcmp(clut_pilot, "1") == 0;
    gpu::load_clut((uint64_t{PSMT8} << 20u) | (uint64_t{tex} << 37u), 0u);
    gpu::flush();
    if (!draw_batch(0x63u))
    {
        return false;
    }
    stats = gpu::persistent_decode_stats();
    if (stats.m_misses != before.m_misses + (enabled ? (clut_enabled ? 4u : 5u) : 0u) ||
        stats.m_hits != before.m_hits + (enabled ? (clut_enabled ? 3u : 2u) : 0u) ||
        stats.m_invalidations != before.m_invalidations + (enabled ? (clut_enabled ? 3u : 4u) : 0u))
    {
        std::fprintf(stderr, "GS persistent decode invalidation mismatch\n");
        return false;
    }
    ++g_setup_generation;
    return true;
}

bool test_persistent_clut()
{
    using namespace ps2::gs;
    constexpr uint32_t fb = 0x1000u, tex = 0x1100u, palette = 0x1200u, direct = 0x1300u;
    const char* pilot = std::getenv("PS2_GS_PERSISTENT_CLUT");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto upload = [](uint32_t bp, uint8_t red, uint8_t alpha)
    {
        State image{};
        image.bitbltbuf = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
        image.trxreg = 1u | (uint64_t{1} << 32u);
        const std::array<uint8_t, 16> bytes{red, 0u, 0u, alpha};
        gpu::image_begin(image);
        gpu::image_data(bytes.data(), bytes.size());
        gpu::flush();
    };
    gpu::texflush();
    // PSMT8H samples the high byte of a 32-bit word: index zero.
    upload(tex, 0u, 0u);
    upload(palette, 0x31u, 0x80u);
    upload(direct, 0x72u, 0x80u);
    const uint64_t clut_tex0 = (uint64_t{PSMT8H} << 20u) | (uint64_t{palette} << 37u);
    gpu::load_clut(clut_tex0, 0u);
    gpu::load_clut(clut_tex0, 0u);
    gpu::flush();
    State state{};
    state.prmodecont = 1u;
    state.colclamp = 1u;
    state.prim = (1u << 4u) | (1u << 8u);
    state.ctx[0].frame = (fb / 32u) | (uint64_t{1} << 16u);
    state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex v{};
    v.a = 0x80u;
    const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 1u, 1u, false};
    std::vector<uint32_t> pixels;
    uint32_t width = 0u, height = 0u;
    const auto draw_batch = [&](uint32_t bp, uint32_t psm, uint8_t expected)
    {
        state.ctx[0].tex0 = bp | (uint64_t{1} << 14u) |
            (uint64_t{psm} << 20u) | (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
        ++g_setup_generation;
        for (uint32_t i = 0u; i < 65u; ++i)
        {
            gpu::draw(state, &v, 1);
        }
        return gpu::display(source, pixels, width, height) &&
            pixels.size() == 1u && (pixels[0] & 0xffu) == expected;
    };
    if (!draw_batch(tex, PSMT8H, 0x31u) ||
        !draw_batch(direct, PSMCT32, 0x72u))
    {
        return false;
    }
    const auto before = gpu::persistent_decode_stats();
    upload(palette, 0x52u, 0x80u);
    // A VRAM palette upload alone must not alter the already latched CLUT.
    if (!draw_batch(tex, PSMT8H, 0x31u))
    {
        return false;
    }
    // A full CLUT ring cycle overwrites the original indexed cache key.
    // The direct-colour cache should remain usable throughout the cycle.
    if (enabled)
    {
        for (uint32_t i = 0u; i < 2048u; ++i)
        {
            // Alternate descriptors without changing CSM1 eight-bit output,
            // so the test still physically wraps the ring with reuse enabled.
            gpu::load_clut(clut_tex0 | (uint64_t{i & 1u} << 56u), 0u);
        }
    }
    else
    {
        gpu::load_clut(clut_tex0, 0u);
    }
    gpu::flush();
    if (!draw_batch(tex, PSMT8H, 0x52u) ||
        !draw_batch(direct, PSMCT32, 0x72u))
    {
        return false;
    }
    const auto after = gpu::persistent_decode_stats();
    if (enabled && (after.m_clut_invalidations != before.m_clut_invalidations + 1u ||
        after.m_invalidations != before.m_invalidations + 1u ||
        after.m_misses != before.m_misses + 1u ||
        after.m_hits != before.m_hits + 2u))
    {
        std::fprintf(stderr, "GS persistent CLUT ring invalidation mismatch\n");
        return false;
    }
    ++g_setup_generation;
    return true;
}

bool test_clut_load_reuse()
{
    using namespace ps2::gs;
    constexpr uint32_t palette = 0x1600u, other = 0x1700u;
    const char* pilot = std::getenv("PS2_GS_CLUT_LOAD_REUSE");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto upload = [](uint32_t bp, uint8_t red)
    {
        State image{};
        image.bitbltbuf = (uint64_t{bp} << 32u) | (uint64_t{1} << 48u);
        image.trxreg = 1u | (uint64_t{1} << 32u);
        const std::array<uint8_t, 16> bytes{red, 0u, 0u, 0x80u};
        gpu::image_begin(image);
        gpu::image_data(bytes.data(), bytes.size());
    };
    const uint64_t full = (uint64_t{PSMT8H} << 20u) | (uint64_t{palette} << 37u);
    const uint64_t partial = (uint64_t{PSMT4} << 20u) |
        (uint64_t{other} << 37u) | (uint64_t{3} << 56u);
    std::array<uint32_t, 512> actual{}, previous{};
    const auto load = [&](uint64_t tex0, uint64_t texclut, bool reuse)
    {
        const auto before = gpu::clut_load_stats();
        gpu::load_clut(tex0, texclut);
        const auto after = gpu::clut_load_stats();
        const uint64_t hit = enabled && reuse ? 1u : 0u;
        return after.m_requested == before.m_requested + 1u &&
            after.m_executed == before.m_executed + 1u - hit &&
            after.m_eliminated == before.m_eliminated + hit;
    };
    const auto read = [&]()
    {
        return gpu::read_clut_checked(actual.data(), actual.size());
    };
    gpu::texflush();
    upload(palette, 0x31u);
    // Two requests in the same submission, then an independent readback.
    if (!load(full, 0u, false) || !load(full, 0u, true) ||
        !read() || actual[0] != 0x80000031u)
    {
        return false;
    }
    previous = actual;
    upload(other, 0x52u);
    if (!load(full, 0u, true) || !read() || actual != previous)
    {
        return false;
    }
    const auto before_write = gpu::clut_load_stats();
    upload(palette, 0x63u);
    if (!load(full, 0u, false) || !read() || actual[0] != 0x80000063u ||
        (enabled && gpu::clut_load_stats().m_invalidations <= before_write.m_invalidations))
    {
        return false;
    }
    // Four-bit load changes only its selected entries; all inherited
    // values must survive both the original and repeated requests.
    previous = actual;
    if (!load(partial, 0u, false) || !read() || actual[0] != previous[0] ||
        actual[48] != 0x80000052u)
    {
        return false;
    }
    for (uint32_t i = 0u; i < actual.size(); ++i)
    {
        if ((i < 48u || i >= 64u) && actual[i] != previous[i])
        {
            return false;
        }
    }
    previous = actual;
    if (!load(partial, 0u, true) || !read() || actual != previous ||
        !load(partial ^ (uint64_t{1} << 56u), 0u, false) || !read() ||
        actual[32] != 0x80000052u)
    {
        return false;
    }
    // CSM2 addresses a horizontal source span; TEXCLUT selects width.
    const uint64_t csm2 = full | (uint64_t{1} << 55u);
    if (!load(csm2, 1u, false) || !read() || actual[0] != 0x80000063u)
    {
        return false;
    }
    previous = actual;
    if (!load(csm2, 1u, true) || !read() || actual != previous)
    {
        return false;
    }
    // A local copy into the palette invalidates the proof.
    State copy{};
    copy.bitbltbuf = uint64_t{other} | (uint64_t{1} << 16u) |
        (uint64_t{palette} << 32u) | (uint64_t{1} << 48u);
    copy.trxreg = 1u | (uint64_t{1} << 32u);
    gpu::local_copy(copy);
    if (!load(csm2, 1u, false) || !read() || actual[0] != 0x80000052u)
    {
        return false;
    }
    State raster{};
    raster.prmodecont = 1u;
    raster.colclamp = 1u;
    raster.ctx[0].frame = (palette / 32u) | (uint64_t{1} << 16u);
    raster.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    Vertex v{};
    v.r = 0x74u;
    v.a = 0x80u;
    ++g_setup_generation;
    gpu::draw(raster, &v, 1);
    gpu::flush();
    if (!load(csm2, 1u, false) || !read() || actual[0] != 0x80000074u)
    {
        return false;
    }
    std::vector<uint32_t> vram, clut;
    uint32_t scale = 1u;
    gpu::read_state(vram, scale, clut);
    gpu::write_state(vram, scale, clut);
    if (!load(csm2, 1u, false) || !read() || actual[0] != 0x80000074u)
    {
        return false;
    }
    previous = actual;
    const bool ok = load(csm2, 1u, true) && read() && actual == previous;
    ++g_setup_generation;
    return ok;
}

bool test_state_write_reuse(ee::c_ee_webgpu_bridge& bridge)
{
    using namespace ps2::gs;
    const char* pilot = std::getenv("PS2_GS_STATE_WRITE_REUSE");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto write = [&](uint32_t reg, uint64_t value, bool packed)
    {
        ee::s_ee_gif_event event{};
        event.m_type = packed ? ee::e_ee_gif_event_type::packed :
            ee::e_ee_gif_event_type::reglist;
        event.m_register = packed ? 0xeu : reg;
        event.m_word0 = value;
        event.m_word1 = packed ? reg : 0u;
        const std::array<uint8_t, 16> bytes{};
        bridge.consume(&event, 1u, bytes.data(), 1u);
    };
    const auto before = bridge.state_write_stats();
    constexpr std::array<uint32_t, 32> regs{
        0x08u, 0x09u, 0x14u, 0x15u, 0x18u, 0x19u, 0x1au, 0x1bu,
        0x1cu, 0x22u, 0x34u, 0x35u, 0x36u, 0x37u, 0x3bu, 0x3du,
        0x40u, 0x41u, 0x42u, 0x43u, 0x44u, 0x45u, 0x46u, 0x47u,
        0x48u, 0x49u, 0x4au, 0x4bu, 0x4cu, 0x4du, 0x4eu, 0x4fu};
    // Establish known values first; then exercise unchanged and changed
    // assignments through both event formats, including both contexts.
    for (const auto reg : regs)
    {
        write(reg, 0u, true);
    }
    const auto established = bridge.state_write_stats();
    const auto generation = g_setup_generation;
    for (const auto reg : regs)
    {
        write(reg, 0u, false);
        write(reg, 1u, true);
        write(reg, 1u, false);
        write(reg, 0u, true);
    }
    const auto after = bridge.state_write_stats();
    if (g_setup_generation - generation != regs.size() * (enabled ? 2u : 4u) ||
        after.m_candidates - established.m_candidates != (enabled ? regs.size() * 4u : 0u) ||
        after.m_eliminated - established.m_eliminated != (enabled ? regs.size() * 2u : 0u) ||
        established.m_candidates - before.m_candidates != (enabled ? regs.size() : 0u))
    {
        return false;
    }
    // Repeated PRIM must still reset incomplete triangle assembly.
    const auto draws = bridge.rendered_primitives();
    write(0u, 3u, true);
    write(5u, 0u, true);
    write(5u, 16u, true);
    const auto prim_generation = g_setup_generation;
    write(0u, 3u, true);
    write(5u, 32u, true);
    if (g_setup_generation != prim_generation + 1u ||
        bridge.rendered_primitives() != draws)
    {
        return false;
    }
    // CLD=1 TEX0 reloads are requests even when the descriptor repeats.
    const uint64_t tex0 = (uint64_t{PSMT8} << 20u) | (uint64_t{1} << 61u);
    const auto clut = gpu::clut_load_stats();
    write(6u, tex0, true);
    write(6u, tex0, true);
    if (gpu::clut_load_stats().m_requested != clut.m_requested + 2u)
    {
        return false;
    }
    const auto side_effect_generation = g_setup_generation;
    write(0x3fu, 0u, true);
    write(0x3fu, 0u, true);
    write(0x53u, 1u, true);
    write(0x53u, 1u, true);
    write(0u, 0u, true);
    gpu::flush();
    return g_setup_generation == side_effect_generation + 5u;
}

bool test_vertex_pairs(ee::c_ee_webgpu_bridge& bridge)
{
    using namespace ps2::gs;
    using type = ee::e_ee_gif_event_type;
    using event = ee::s_ee_gif_event;
    constexpr uint32_t fb = 0x1800u;
    const char* pilot = std::getenv("PS2_GS_VERTEX_PAIRS");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto make = [](type kind, uint32_t reg, uint64_t low, uint64_t high = 0u)
    {
        event e{};
        e.m_type = kind;
        e.m_register = reg;
        e.m_word0 = low;
        e.m_word1 = high;
        return e;
    };
    const auto send = [&](const event* events, size_t count)
    {
        const std::array<uint8_t, 16> bytes{};
        bridge.consume(events, count, bytes.data(), 1u);
    };
    const auto write = [&](uint32_t reg, uint64_t value)
    {
        const auto e = make(type::packed, 0xeu, value, reg);
        send(&e, 1u);
    };
    std::vector<uint32_t> reference, candidate;
    const auto run = [&](bool fused, std::vector<uint32_t>& result)
    {
        if (!bridge.flush_committed())
        {
            return false;
        }
        gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
            std::vector<uint32_t>(512u, 0u));
        write(0u, 0u);
        write(0x1au, 1u);
        write(0x18u, 0u);
        write(0x22u, 0u);
        write(0x40u, (uint64_t{63} << 16u) | (uint64_t{63} << 48u));
        write(0x46u, 1u);
        write(0x47u, 0u);
        write(0x4au, 0u);
        write(0x4cu, fb / 32u | (uint64_t{1} << 16u));
        write(0x4eu, uint64_t{1} << 32u);
        write(0x0au, uint64_t{0x79} << 56u);
        if (!bridge.flush_committed())
        {
            return false;
        }
        const auto before = bridge.vertex_pair_stats();
        const auto draws = bridge.rendered_primitives();
        const auto submit_pair = [&](const event& a, const event& b)
        {
            const std::array<event, 2> pair{a, b};
            if (fused)
            {
                send(pair.data(), pair.size());
            }
            else
            {
                send(pair.data(), 1u);
                send(pair.data() + 1u, 1u);
            }
        };
        // STQ changes the packed Q latch; REGLIST RGBAQ carries its own Q.
        const auto stq = make(type::packed, 2u, 0u, 0x3f000000u);
        send(&stq, 1u);
        for (uint32_t i = 0u; i < 5u; ++i)
        {
            const uint32_t reg = i == 0u ? 4u : i == 1u ? 5u :
                i == 2u ? 12u : i == 3u ? 13u : 5u;
            const uint64_t color = uint64_t{0x23u + i} | (uint64_t{0x45} << 32u);
            const uint64_t color_hi = 0x67u | (uint64_t{0x80} << 32u);
            const uint64_t xy = uint64_t{(i + 1u) * 16u} | (uint64_t{16} << 32u);
            const uint64_t z = uint64_t{0x12340u} | (uint64_t{0x790} << 32u) |
                (i == 4u ? uint64_t{1} << 47u : 0u);
            submit_pair(make(type::packed, 1u, color, color_hi),
                make(type::packed, reg, xy, z));
        }
        for (uint32_t i = 0u; i < 4u; ++i)
        {
            const uint32_t reg = i == 0u ? 4u : i == 1u ? 5u : i == 2u ? 12u : 13u;
            const uint64_t color = 0x80674530u + i | (uint64_t{0x3f800000} << 32u);
            const uint64_t xyz = uint64_t{(i + 1u) * 16u} | (uint64_t{32} << 16u) |
                (uint64_t{0x1234} << 32u) | (uint64_t{0x79} << 56u);
            submit_pair(make(type::reglist, 1u, color), make(type::reglist, reg, xyz));
        }
        // A tag between colour and XYZ must not be fused.
        const std::array<event, 3> boundary{
            make(type::packed, 1u, 0x55u | (uint64_t{0x45} << 32u),
                0x67u | (uint64_t{0x80} << 32u)),
            make(type::tag, 0u, 0u),
            make(type::packed, 5u, uint64_t{96} | (uint64_t{16} << 32u), 0u)};
        send(boundary.data(), boundary.size());
        if (!bridge.flush_committed())
        {
            return false;
        }
        const auto after = bridge.vertex_pair_stats();
        const bool hits = enabled && fused;
        if (after.m_packed - before.m_packed != (hits ? 5u : 0u) ||
            after.m_reglist - before.m_reglist != (hits ? 4u : 0u) ||
            bridge.rendered_primitives() - draws != 5u)
        {
            return false;
        }
        std::vector<uint32_t> pixels, clut;
        uint32_t width = 0u, height = 0u, scale = 1u;
        const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 8u, 4u, false};
        if (!gpu::display(source, pixels, width, height) || pixels.size() != 32u ||
            (pixels[9u] & 0xffffffu) != 0x674523u ||
            (pixels[10u] & 0xffffffu) != 0x674524u ||
            (pixels[11u] & 0xffffffu) != 0u ||
            (pixels[12u] & 0xffffffu) != 0u ||
            (pixels[13u] & 0xffffffu) != 0u ||
            (pixels[14u] & 0xffffffu) != 0x674555u ||
            (pixels[17u] & 0xffffffu) != 0x674530u ||
            (pixels[18u] & 0xffffffu) != 0x674531u ||
            (pixels[19u] & 0xffffffu) != 0u ||
            (pixels[20u] & 0xffffffu) != 0u)
        {
            return false;
        }
        gpu::read_state(result, scale, clut);
        return scale == 1u && result.size() == kMemorySize / 4u;
    };
    return run(false, reference) && run(true, candidate) && reference == candidate;
}

bool test_vertex_triplets(ee::c_ee_webgpu_bridge& bridge)
{
    using namespace ps2::gs;
    using type = ee::e_ee_gif_event_type;
    using event = ee::s_ee_gif_event;
    constexpr uint32_t fb = 0x1800u, tex = 0x1900u;
    const char* pilot = std::getenv("PS2_GS_VERTEX_TRIPLETS");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto make = [](type kind, uint32_t reg, uint64_t low, uint64_t high = 0u)
    {
        event e{};
        e.m_type = kind;
        e.m_register = reg;
        e.m_word0 = low;
        e.m_word1 = high;
        return e;
    };
    const auto send = [&](const event* events, size_t count)
    {
        const std::array<uint8_t, 16> bytes{};
        bridge.consume(events, count, bytes.data(), 1u);
    };
    const auto write = [&](uint32_t reg, uint64_t value)
    {
        const auto e = make(type::packed, 0xeu, value, reg);
        send(&e, 1u);
    };
    const auto run = [&](bool fused, std::vector<uint32_t>& result)
    {
        if (!bridge.flush_committed())
        {
            return false;
        }
        gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
            std::vector<uint32_t>(512u, 0u));
        State image{};
        image.bitbltbuf = (uint64_t{tex} << 32u) | (uint64_t{1} << 48u);
        image.trxreg = 2u | (uint64_t{2} << 32u);
        const std::array<uint8_t, 16> texture{
            0x11u, 0u, 0u, 0x80u, 0x22u, 0u, 0u, 0x80u,
            0x33u, 0u, 0u, 0x80u, 0x44u, 0u, 0u, 0x80u};
        gpu::image_begin(image);
        gpu::image_data(texture.data(), texture.size());
        gpu::flush();
        write(0x1au, 1u);
        write(0x18u, 0u);
        write(0x22u, 0u);
        write(0x40u, (uint64_t{63} << 16u) | (uint64_t{63} << 48u));
        write(0x46u, 1u);
        write(0x47u, 0u);
        write(0x4au, 0u);
        write(0x4cu, fb / 32u | (uint64_t{1} << 16u));
        write(0x4eu, uint64_t{1} << 32u);
        write(0x08u, 0u);
        write(0x14u, 0u);
        write(0x06u, tex | (uint64_t{1} << 14u) | (uint64_t{1} << 26u) |
            (uint64_t{1} << 30u) | (uint64_t{1} << 34u) | (uint64_t{1} << 35u));
        const auto tag = make(type::tag, 0u, 0u);
        send(&tag, 1u);
        if (!bridge.flush_committed())
        {
            return false;
        }
        const auto before = bridge.vertex_triplet_stats();
        const auto draws = bridge.rendered_primitives();
        const auto submit = [&](const event& coordinate, const event& color,
            const event& position, bool color_first)
        {
            const std::array<event, 3> triplet{
                color_first ? color : coordinate,
                color_first ? coordinate : color, position};
            if (fused)
            {
                send(triplet.data(), triplet.size());
            }
            else
            {
                for (const auto& e : triplet)
                {
                    send(&e, 1u);
                }
            }
        };
        const auto packed_color = make(type::packed, 1u,
            0x80u | (uint64_t{0x80} << 32u), 0x80u | (uint64_t{0x80} << 32u));
        const auto reglist_color = make(type::reglist, 1u,
            0x80808080u | (uint64_t{0x3f800000} << 32u));
        const auto packed_xyz = [&](uint32_t x)
        {
            return make(type::packed, 5u, uint64_t{x * 16u}, 0u);
        };
        const auto reglist_xyz = [&](uint32_t x)
        {
            return make(type::reglist, 5u, uint64_t{x * 16u});
        };
        // STQ before RGBAQ captures the new Q=2. STQ after RGBAQ
        // changes the latch to Q=1 but must retain Q=2 in the vertex.
        write(0u, 1u << 4u);
        submit(make(type::packed, 2u, 0x3f800000u, 0x40000000u),
            packed_color, packed_xyz(0u), false);
        submit(make(type::packed, 2u, 0x3f800000u |
            (uint64_t{0x3f800000} << 32u), 0x3f800000u),
            packed_color, packed_xyz(1u), true);
        write(0u, (1u << 4u) | (1u << 8u));
        submit(make(type::packed, 3u, uint64_t{16} << 32u),
            packed_color, packed_xyz(2u), false);
        submit(make(type::packed, 3u, 16u),
            packed_color, packed_xyz(3u), true);
        write(0u, 1u << 4u);
        submit(make(type::reglist, 2u, uint64_t{0x3f000000} << 32u),
            reglist_color, reglist_xyz(4u), false);
        submit(make(type::reglist, 2u, 0x3f000000u |
            (uint64_t{0x3f000000} << 32u)),
            reglist_color, reglist_xyz(5u), true);
        write(0u, (1u << 4u) | (1u << 8u));
        submit(make(type::reglist, 3u, 16u | (uint64_t{16} << 16u)),
            reglist_color, reglist_xyz(6u), false);
        submit(make(type::reglist, 3u, 0u),
            reglist_color, reglist_xyz(7u), true);
        // A tag interrupts the triplet. A non-kicking vertex still
        // consumes its attributes, but cannot draw or count as fusion.
        const std::array<event, 4> boundary{
            make(type::packed, 3u, 0u), tag, packed_color,
            make(type::packed, 13u, 0u)};
        send(boundary.data(), boundary.size());
        if (!bridge.flush_committed())
        {
            return false;
        }
        const auto after = bridge.vertex_triplet_stats();
        const uint64_t hits = enabled && fused ? 4u : 0u;
        if (after.m_packed - before.m_packed != hits ||
            after.m_reglist - before.m_reglist != hits ||
            bridge.rendered_primitives() - draws != 8u)
        {
            return false;
        }
        std::vector<uint32_t> pixels, clut;
        uint32_t width = 0u, height = 0u, scale = 1u;
        const gpu::DisplaySource source{fb, 1u, PSMCT32, 0u, 0u, 8u, 1u, false};
        constexpr std::array<uint32_t, 8> expected{
            0x22u, 0x44u, 0x33u, 0x22u, 0x33u, 0x44u, 0x44u, 0x11u};
        if (!gpu::display(source, pixels, width, height) || pixels.size() != expected.size())
        {
            return false;
        }
        for (size_t i = 0u; i < expected.size(); ++i)
        {
            if ((pixels[i] & 0xffffffu) != expected[i])
            {
                std::fprintf(stderr, "GS textured vertex sample mismatch at %zu: %08x expected %08x\n",
                    i, pixels[i], expected[i]);
                return false;
            }
        }
        gpu::read_state(result, scale, clut);
        return scale == 1u && result.size() == kMemorySize / 4u;
    };
    std::vector<uint32_t> reference, candidate;
    return run(false, reference) && run(true, candidate) && reference == candidate;
}

bool test_bulk_positions(ee::c_ee_webgpu_bridge& bridge)
{
    using namespace ps2::gs;
    using type = ee::e_ee_gif_event_type;
    using event = ee::s_ee_gif_event;
    constexpr uint32_t fb = 0x1800u;
    const char* pilot = std::getenv("PS2_GS_BULK_POSITIONS");
    const bool enabled = pilot != nullptr && std::strcmp(pilot, "1") == 0;
    const auto send = [&](const event* events, size_t count)
    {
        const std::array<uint8_t, 16> bytes{};
        bridge.consume(events, count, bytes.data(), 1u);
    };
    const auto write = [&](uint32_t reg, uint64_t value)
    {
        event e{};
        e.m_type = type::packed;
        e.m_register = 0xeu;
        e.m_word0 = value;
        e.m_word1 = reg;
        send(&e, 1u);
    };
    const auto run = [&](bool grouped, std::vector<uint32_t>& result,
        std::array<uint64_t, 8>& draw_counts)
    {
        if (!bridge.flush_committed())
        {
            return false;
        }
        gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
            std::vector<uint32_t>(512u, 0u));
        write(0x1au, 1u);
        write(0x18u, 0u);
        write(0x22u, 0u);
        write(0x40u, (uint64_t{63} << 16u) | (uint64_t{63} << 48u));
        write(0x46u, 1u);
        write(0x47u, 0u);
        write(0x4au, 0u);
        write(0x4cu, fb / 32u | (uint64_t{1} << 16u));
        write(0x4eu, uint64_t{1} << 32u);
        write(0x0au, uint64_t{0x79} << 56u);
        if (!bridge.flush_committed())
        {
            return false;
        }
        const auto before = bridge.bulk_position_stats();
        for (uint32_t prim = 0u; prim < 8u; ++prim)
        {
            write(0u, prim);
            write(1u, (0x80674520u + prim) | (uint64_t{0x3f800000} << 32u));
            if (!bridge.flush_committed())
            {
                return false;
            }
            const auto draws = bridge.rendered_primitives();
            const auto position = [&](bool packed, uint32_t i)
            {
                event e{};
                e.m_type = packed ? type::packed : type::reglist;
                e.m_register = i % 7u == 3u ? 12u : i % 7u == 4u ? 13u :
                    i % 2u == 0u ? 4u : 5u;
                const bool fog = e.m_register == 4u || e.m_register == 12u;
                const uint32_t x = (4u + (i % 3u) * 4u) * 16u;
                const uint32_t y = (prim * 8u + (i % 3u == 2u ? 5u : 1u)) * 16u;
                const uint32_t z = 0x1234u + i;
                if (packed)
                {
                    e.m_word0 = x | (uint64_t{y} << 32u);
                    e.m_word1 = (fog ? z << 4u : z) |
                        (uint64_t{0x790} << 32u) |
                        (i % 11u == 6u ? uint64_t{1} << 47u : 0u);
                }
                else
                {
                    e.m_word0 = x | (uint64_t{y} << 16u) |
                        (uint64_t{z} << 32u) | (fog ? uint64_t{0x79} << 56u : 0u);
                }
                return e;
            };
            // Start with a partial primitive. The two 70-event spans
            // exercise the 64-event cap and encoding transition without
            // resetting the existing strip/fan or independent queue.
            const auto prefix = position(true, 0u);
            send(&prefix, 1u);
            std::vector<event> events;
            for (uint32_t i = 1u; i <= 70u; ++i)
            {
                events.push_back(position(true, i));
            }
            for (uint32_t i = 71u; i <= 140u; ++i)
            {
                events.push_back(position(false, i));
            }
            event tag{};
            tag.m_type = type::tag;
            events.push_back(tag);
            events.push_back(position(false, 141u));
            events.push_back(position(false, 142u));
            if (grouped)
            {
                send(events.data(), events.size());
            }
            else
            {
                for (const auto& e : events)
                {
                    send(&e, 1u);
                }
            }
            if (!bridge.flush_committed())
            {
                return false;
            }
            draw_counts[prim] = bridge.rendered_primitives() - draws;
            if ((prim == 7u && draw_counts[prim] != 0u) ||
                (prim != 7u && draw_counts[prim] == 0u))
            {
                return false;
            }
        }
        const auto after = bridge.bulk_position_stats();
        const bool hits = enabled && grouped;
        if (after.m_runs - before.m_runs != (hits ? 40u : 0u) ||
            after.m_vertices - before.m_vertices != (hits ? 1136u : 0u))
        {
            return false;
        }
        std::vector<uint32_t> clut;
        uint32_t scale = 1u;
        gpu::read_state(result, scale, clut);
        return scale == 1u && result.size() == kMemorySize / 4u &&
            std::any_of(result.begin(), result.end(),
                [](uint32_t value) { return value != 0u; });
    };
    std::vector<uint32_t> reference, candidate;
    std::array<uint64_t, 8> reference_draws{}, candidate_draws{};
    return run(false, reference, reference_draws) &&
        run(true, candidate, candidate_draws) &&
        reference == candidate && reference_draws == candidate_draws;
}

// A fractional sprite covers a 2x2 red atlas region. The adjacent texels
// are green, so sampling outside the right/bottom edge is observable.
// Check both magnified sampling and the existing integer-snapped copy path.
bool test_fractional_sprite_edges(uint32_t scale)
{
    using namespace ps2::gs;
    constexpr uint32_t red = 0x800000ffu;
    constexpr uint32_t green = 0x8000ff00u;
    const std::array<uint32_t, 16> pixels{
        red, red, green, green,
        red, red, green, green,
        green, green, green, green,
        green, green, green, green,
    };
    for (const bool snapped : {false, true})
    {
        gpu::write_state(std::vector<uint32_t>(kMemorySize / 4u, 0u), 1u,
                         std::vector<uint32_t>(512u, 0u));
        State state{};
        state.bitbltbuf = (uint64_t{128} << 32u) | (uint64_t{1} << 48u);
        state.trxreg = 4u | (uint64_t{4} << 32u);
        state.trxdir = 0u;
        gpu::image_begin(state);
        gpu::image_data(reinterpret_cast<const uint8_t*>(pixels.data()), sizeof(pixels));
        state.prim = 6u | 0x10u | 0x100u;
        state.prmodecont = 1u;
        state.ctx[0].frame = uint64_t{1} << 16u;
        state.ctx[0].zbuf = uint64_t{1} << 32u;
        state.ctx[0].scissor = (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
        state.ctx[0].tex0 = 128u | (uint64_t{1} << 14u) |
            (uint64_t{2} << 26u) | (uint64_t{2} << 30u) |
            (uint64_t{1} << 34u) | (uint64_t{1} << 35u);
        state.ctx[0].clamp = 5u;
        gpu::texflush();
        std::array<Vertex, 2> vertices{};
        vertices[0].q = vertices[1].q = 1.0f;
        vertices[0].x = vertices[0].y = 8u;
        vertices[1].x = vertices[1].y = snapped ? 40u : 72u;
        vertices[1].u = vertices[1].v = 32u;
        vertices[1].a = 128u;
        gpu::draw(state, vertices.data(), 2);
        gpu::flush();
        std::vector<uint32_t> rgba;
        uint32_t width = 0u, height = 0u;
        if (!gpu::display({0u, 1u, PSMCT32, 0u, 0u, 8u, 8u, false}, rgba, width, height) ||
            width != 8u * scale || height != 8u * scale ||
            rgba.size() != static_cast<size_t>(width) * height)
        {
            return false;
        }
        const uint32_t first = snapped ? scale : (scale + 1u) / 2u;
        const uint32_t end = snapped ? 3u * scale : 4u * scale + (scale + 1u) / 2u;
        for (uint32_t y = 0u; y < height; ++y)
        {
            for (uint32_t x = 0u; x < width; ++x)
            {
                const bool inside = x >= first && x < end && y >= first && y < end;
                const uint32_t expected = inside ? (red & 0xffffffu) : 0u;
                if ((rgba[y * width + x] & 0xffffffu) != expected)
                {
                    std::fprintf(stderr, "sprite edge mismatch at (%u,%u), scale=%u snapped=%u: %08x expected %08x\n",
                        x, y, scale, snapped ? 1u : 0u, rgba[y * width + x], expected);
                    return false;
                }
            }
        }
    }
    std::printf("fractional sprite edges, scale=%u: PASS\n", scale);
    return true;
}
}

int main(int argc, char** argv)
{
    if (!test_ordered_tile_bins())
    {
        std::fprintf(stderr, "GS ordered tile-list ABI mismatch\n");
        return 1;
    }
    std::puts("GS ordered tile-list ABI: PASS");
    if (!test_capture_codec())
    {
        std::fprintf(stderr, "GS capture codec failed\n");
        return 1;
    }
    std::puts("GS capture codec: PASS");
    if (!test_vram_block_mask())
    {
        std::fprintf(stderr, "GS physical VRAM block mask failed\n");
        return 1;
    }
    std::puts("GS physical VRAM block mask: PASS");
    const bool sprite_edges = argc == 2 &&
        (std::strcmp(argv[1], "1") == 0 || std::strcmp(argv[1], "2") == 0 ||
         std::strcmp(argv[1], "3") == 0 || std::strcmp(argv[1], "4") == 0);
    if (argc != 1 && !sprite_edges && (argc != 3 || std::strcmp(argv[1], "--replay") != 0))
    {
        std::fprintf(stderr, "usage: ee_webgpu_native_smoke [--replay FILE | 1 | 2 | 3 | 4]\n");
        return 1;
    }
    using ps2::gs::gpu::DisplaySource;
    ee::c_ee_webgpu_bridge bridge{};
    if (!bridge.init())
    {
        // No WebGPU adapter available on this runner.
        // CTest may report this as skipped; strict CI can require one.
        std::fprintf(stderr, "native WebGPU initialization failed\n");
        return std::getenv("EE_WEBGPU_REQUIRE_ADAPTER") ? 1 : 77;
    }

    if (sprite_edges)
    {
        return test_fractional_sprite_edges(static_cast<uint32_t>(std::atoi(argv[1]))) ? 0 : 1;
    }

    if (argc == 1 && std::getenv("PS2_GS_TEST_UNIFORM_SNAPSHOT") != nullptr)
    {
        return test_uniform_feedback_snapshot() ? 0 : 1;
    }

    if (argc == 1 && std::getenv("PS2_GS_TEST_UNIFORM_COPY") != nullptr)
    {
        return test_uniform_sample_copy() ? 0 : 1;
    }

    if (argc == 1 && std::getenv("PS2_GS_TEST_SCALED_RESOLVE") != nullptr)
    {
        return test_scaled_resolve() ? 0 : 1;
    }

    if (argc == 3)
    {
        t_file file(std::fopen(argv[2], "rb"));
        if (!file || !replay_capture(file.get(), bridge))
        {
            std::fprintf(stderr, "GS capture replay failed\n");
            return 1;
        }
        const auto stats = ps2::gs::gpu::block_feedback_stats();
        std::fprintf(stderr, "GS feedback candidates skipped: draw=%llu snapshot=%llu\n",
            static_cast<unsigned long long>(stats.m_draw_candidates_skipped),
            static_cast<unsigned long long>(stats.m_snapshot_candidates_skipped));
        std::fprintf(stderr, "GS GPU binning dispatches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_binning_dispatches()));
        std::fprintf(stderr, "GS GPU indirect raster dispatches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_indirect_dispatches()));
        std::fprintf(stderr, "GS GPU coarse binning dispatches=%llu parallel compaction dispatches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_coarse_binning_dispatches()),
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_parallel_compaction_dispatches()));
        std::fprintf(stderr, "GS subgroup compact active=%u runs=%llu\n",
            ps2::gs::gpu::subgroup_compaction_active() ? 1u : 0u,
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_subgroup_compactions()));
        std::fprintf(stderr, "GS subgroup coarse active=%u runs=%llu\n",
            ps2::gs::gpu::subgroup_coarse_active() ? 1u : 0u,
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_subgroup_coarse_dispatches()));
        std::fprintf(stderr, "GS subgroup fine active=%u runs=%llu\n",
            ps2::gs::gpu::subgroup_fine_active() ? 1u : 0u,
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_subgroup_fine_dispatches()));
        std::fprintf(stderr, "GS GPU triangle setup dispatches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::gpu_triangle_setup_dispatches()));
        std::fprintf(stderr, "GS register-resident batches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::register_resident_batches()));
        std::fprintf(stderr, "GS textured register-resident batches=%llu\n",
            static_cast<unsigned long long>(ps2::gs::gpu::register_resident_textured_batches()));
        const auto decode = ps2::gs::gpu::persistent_decode_stats();
        std::fprintf(stderr, "GS persistent decode hits=%llu misses=%llu invalidations=%llu clut_invalidations=%llu\n",
            static_cast<unsigned long long>(decode.m_hits),
            static_cast<unsigned long long>(decode.m_misses),
            static_cast<unsigned long long>(decode.m_invalidations),
            static_cast<unsigned long long>(decode.m_clut_invalidations));
        const auto clut = ps2::gs::gpu::clut_load_stats();
        std::fprintf(stderr, "GS CLUT loads requested=%llu executed=%llu eliminated=%llu invalidations=%llu\n",
            static_cast<unsigned long long>(clut.m_requested),
            static_cast<unsigned long long>(clut.m_executed),
            static_cast<unsigned long long>(clut.m_eliminated),
            static_cast<unsigned long long>(clut.m_invalidations));
        const auto writes = bridge.state_write_stats();
        std::fprintf(stderr, "GS state writes candidates=%llu eliminated=%llu\n",
            static_cast<unsigned long long>(writes.m_candidates),
            static_cast<unsigned long long>(writes.m_eliminated));
        const auto pairs = bridge.vertex_pair_stats();
        std::fprintf(stderr, "GS fused vertex pairs packed=%llu reglist=%llu\n",
            static_cast<unsigned long long>(pairs.m_packed),
            static_cast<unsigned long long>(pairs.m_reglist));
        const auto triplets = bridge.vertex_triplet_stats();
        std::fprintf(stderr, "GS fused vertex triplets packed=%llu reglist=%llu\n",
            static_cast<unsigned long long>(triplets.m_packed),
            static_cast<unsigned long long>(triplets.m_reglist));
        const auto bulk = bridge.bulk_position_stats();
        std::fprintf(stderr, "GS bulk position runs=%llu vertices=%llu\n",
            static_cast<unsigned long long>(bulk.m_runs),
            static_cast<unsigned long long>(bulk.m_vertices));
        return 0;
    }
    if (!test_capture_replay(bridge))
    {
        std::fprintf(stderr, "GS capture round-trip replay failed\n");
        return 1;
    }
    std::puts("GS capture round-trip replay: PASS");
    if (!test_upload_block_order())
    {
        std::fprintf(stderr, "GS upload block ordering failed\n");
        return 1;
    }
    std::puts("GS upload block ordering: PASS");
    if (!test_upload_raster_dependencies())
    {
        std::fprintf(stderr, "GS upload/raster dependency ordering failed\n");
        return 1;
    }
    std::puts("GS upload/raster dependency ordering: PASS");
    if (!test_block_feedback())
    {
        std::fprintf(stderr, "GS block feedback failed\n");
        return 1;
    }
    std::puts("GS block feedback: PASS");
    if (!test_gpu_binning())
    {
        std::fprintf(stderr, "GS GPU binning failed\n");
        return 1;
    }
    std::puts("GS GPU binning: PASS");
    if (!test_gpu_triangle_setup())
    {
        std::fprintf(stderr, "GS GPU triangle setup failed\n");
        return 1;
    }
    std::puts("GS GPU triangle setup: PASS");
    if (!test_gpu_triangle_cull())
    {
        std::fprintf(stderr, "GS GPU triangle cull failed\n");
        return 1;
    }
    std::puts("GS GPU triangle cull: PASS");
    if (!test_register_resident_raster())
    {
        std::fprintf(stderr, "GS register-resident raster failed\n");
        return 1;
    }
    std::puts("GS register-resident raster: PASS");
    if (!test_textured_resident_raster())
    {
        std::fprintf(stderr, "GS textured register-resident raster failed\n");
        return 1;
    }
    std::puts("GS textured register-resident raster: PASS");
    if (!test_persistent_decode())
    {
        std::fprintf(stderr, "GS persistent decode failed\n");
        return 1;
    }
    std::puts("GS persistent decode: PASS");
    if (!test_persistent_clut())
    {
        std::fprintf(stderr, "GS persistent CLUT failed\n");
        return 1;
    }
    std::puts("GS persistent CLUT: PASS");
    if (!test_clut_load_reuse())
    {
        std::fprintf(stderr, "GS redundant CLUT load reuse failed\n");
        return 1;
    }
    std::puts("GS redundant CLUT load reuse: PASS");

    ps2::gs::State state{};
    state.bitbltbuf = uint64_t{1} << 48u; // DBP=0, DBW=1, PSMCT32
    state.trxpos = 0u;
    state.trxreg = 1u | (uint64_t{1} << 32u); // one pixel
    state.trxdir = 0u;
    const uint8_t pixel[16] = {
        0x33u, 0x66u, 0x99u, 0xffu, 0u, 0u, 0u, 0u,
        0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u
    };
    ps2::gs::gpu::image_begin(state);
    ps2::gs::gpu::image_data(pixel, sizeof(pixel));
    ps2::gs::gpu::flush();

    const DisplaySource source{
        0u, 1u, ps2::gs::PSMCT32, 0u, 0u, 1u, 1u, false
    };
    std::vector<uint32_t> rgba;
    uint32_t width = 0u, height = 0u;
    if (!ps2::gs::gpu::display(source, rgba, width, height) ||
        width != 1u || height != 1u || rgba.size() != 1u ||
        (rgba[0] & 0x00ffffffu) == 0u)
    {
        std::fprintf(stderr,
            "native GS WebGPU upload/display failed: %ux%u pixels=%zu"
            " first=%08x\n",
            width, height, rgba.size(), rgba.empty() ? 0u : rgba.front());
        return 1;
    }

    // Exercise the actual raster compute pipeline, not merely the
    // host-to-local upload/GS display compute pipelines. The 1x1
    // point primitive is written at (2,2), away from the texture upload.
    state.prim = 0u; // point
    state.prmodecont = 1u;
    state.ctx[0].frame = uint64_t{1} << 16u; // FBW=1, PSMCT32
    state.ctx[0].scissor =
        (uint64_t{63} << 16u) | (uint64_t{63} << 48u);
    ps2::gs::Vertex vertex{};
    vertex.x = 32u;
    vertex.y = 32u;
    vertex.z = 0u;
    vertex.r = 0x11u;
    vertex.g = 0x55u;
    vertex.b = 0xaau;
    vertex.a = 0x80u;
    vertex.q = 1.0f;
    ps2::gs::gpu::draw(state, &vertex, 1);
    ps2::gs::gpu::flush();

    const DisplaySource raster_source{
        0u, 1u, ps2::gs::PSMCT32, 0u, 0u, 4u, 4u, false
    };
    rgba.clear();
    width = height = 0u;
    if (!ps2::gs::gpu::display(
            raster_source, rgba, width, height) ||
        width != 4u || height != 4u || rgba.size() != 16u ||
        (rgba[2u + 2u * 4u] & 0x00ffffffu) == 0u)
    {
        std::fprintf(stderr,
            "native GS WebGPU point raster failed: %ux%u pixels=%zu "
            "at(2,2)=%08x\n",
            width, height, rgba.size(),
            rgba.size() >= 11u ? rgba[10u] : 0u);
        return 1;
    }

    // The CPU reference never rasterized the point above. Guest reverse
    // DMA must nevertheless observe its actual GPU color, with zero
    // padding, rather than returning CPU mirror zeros.
    {
        ee::c_ee_gs_state gs{};
        gs.bind_committed_event_observer(&bridge,
            &ee::c_ee_webgpu_bridge::committed_gif_events);
        gs.bind_vram_readback(&bridge, &ee::c_ee_webgpu_bridge::read_vram);
        std::array<uint8_t, 16> downloaded{};
        if (!write_register(gs, 0x50u, uint64_t{1} << 16u) ||
            !write_register(gs, 0x51u, 2u | (uint64_t{2} << 16u)) ||
            !write_register(gs, 0x52u, 1u | (uint64_t{1} << 32u)) ||
            !write_register(gs, 0x53u, 1u) ||
            !gs.read_image(downloaded.data(), 1u) ||
            downloaded[0] != 0x11u || downloaded[1] != 0x55u ||
            downloaded[2] != 0xaau ||
            !std::all_of(downloaded.begin() + 4, downloaded.end(),
                [](uint8_t value) { return value == 0u; }))
        {
            std::fprintf(stderr, "GPU raster -> guest reverse DMA failed\n");
            return 1;
        }
        std::puts("GPU raster -> guest reverse DMA: PASS");
    }

    // Interleave overlapping opaque draws in separate tile columns.
    // Both pixels must contain the final submitted primitive's color.
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        vertex.x = (i & 1u) != 0u ? 17u * 16u : 2u * 16u;
        vertex.r = static_cast<uint8_t>(0x20u + i);
        vertex.g = 0x55u;
        vertex.b = 0xaau;
        ps2::gs::gpu::draw(state, &vertex, 1);
    }
    ps2::gs::gpu::flush();
    const DisplaySource ordered_source{
        0u, 1u, ps2::gs::PSMCT32, 0u, 0u, 20u, 4u, false
    };
    std::vector<uint32_t> ordered_pixels;
    uint32_t ordered_width = 0u, ordered_height = 0u;
    if (!ps2::gs::gpu::display(ordered_source, ordered_pixels,
            ordered_width, ordered_height) ||
        ordered_width != 20u || ordered_height != 4u ||
        ordered_pixels.size() != 80u ||
        (ordered_pixels[42u] & 0x00ffffffu) != 0x00aa5522u ||
        (ordered_pixels[57u] & 0x00ffffffu) != 0x00aa5523u)
    {
        std::fprintf(stderr, "GS overlapping draw order mismatch\n");
        return 1;
    }
    std::puts("GS overlapping draw order: PASS");

    if (!compare_transfer_formats(bridge) ||
        !compare_transfer_formats(bridge, true) || !compare_clut(bridge) ||
        !compare_clut(bridge, true) || !test_gpu_only_transactions(bridge))
    {
        return 1;
    }

    if (!test_state_write_reuse(bridge))
    {
        std::fprintf(stderr, "GS redundant state write reuse failed\n");
        return 1;
    }
    std::puts("GS redundant state write reuse: PASS");
    if (!test_vertex_pairs(bridge))
    {
        std::fprintf(stderr, "GS fused vertex pair parity failed\n");
        return 1;
    }
    std::puts("GS fused vertex pair parity: PASS");
    if (!test_vertex_triplets(bridge))
    {
        std::fprintf(stderr, "GS fused textured vertex triplet parity failed\n");
        return 1;
    }
    std::puts("GS fused textured vertex triplet parity: PASS");
    if (!test_bulk_positions(bridge))
    {
        std::fprintf(stderr, "GS bulk position parity failed\n");
        return 1;
    }
    std::puts("GS bulk position parity: PASS");

    std::printf("native GS WebGPU compute: PASS "
                "(upload=%08x point=%08x)\n", rgba[0], rgba[10u]);
    // The existing GPU-only rollback and overlap fixture also runs
    // through the deferred observer. VRAM readback fences must drain
    // the original committed order, not sample stale GPU state.
    if (!bridge.enable_async() || !test_gpu_only_transactions(bridge) ||
        !bridge.flush_committed() || !bridge.worker_healthy())
    {
        std::fprintf(stderr, "deferred WebGPU transaction parity failed\n");
        return 1;
    }
    if (!test_vertex_pairs(bridge))
    {
        std::fprintf(stderr, "deferred GS fused vertex pair parity failed\n");
        return 1;
    }
    if (!test_vertex_triplets(bridge))
    {
        std::fprintf(stderr, "deferred GS fused textured vertex triplet parity failed\n");
        return 1;
    }
    if (!test_bulk_positions(bridge))
    {
        std::fprintf(stderr, "deferred GS bulk position parity failed\n");
        return 1;
    }
    bridge.write_worker_statistics(stderr);
    ps2::gs::gpu::wait_idle();
    ps2::gs::gpu::collect_timestamp_profile();
    const auto timestamps = ps2::gs::gpu::timestamp_profile();
    if (timestamps.m_compute_passes == 0u ||
        timestamps.m_submitted_queries > timestamps.m_compute_passes ||
        timestamps.m_completed_queries + timestamps.m_failed_queries >
            timestamps.m_submitted_queries ||
        timestamps.m_submitted_queries - timestamps.m_completed_queries -
            timestamps.m_failed_queries > timestamps.m_slot_capacity ||
        (timestamps.m_supported && timestamps.m_slot_capacity != 8u) ||
        (!timestamps.m_supported && (timestamps.m_submitted_queries != 0u ||
            timestamps.m_slot_capacity != 0u)))
    {
        std::fprintf(stderr, "GPU timestamp accounting is inconsistent\n");
        return 1;
    }
    ee::write_gpu_timestamp_profile_json(stderr, timestamps);
    std::fputc('\n', stderr);
    return 0;
}
