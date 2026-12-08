#include "native_cli_detail.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <vector>

namespace ps2_backend::native_cli_detail
{
    int probe_ntfs(t_cli_char** argv)
    {
        // Read-only diagnostic, independent of any persistent
        // proof, generation activation or guest execution.
        const auto started = std::chrono::steady_clock::now();
        const auto baseline = ps2_backend::digest_regular_file(argv[2]);
        const auto hashed = std::chrono::steady_clock::now();
        const auto cold = ps2_backend::verify_incremental_file(argv[2], baseline.sha256);
        const auto checkpointed = std::chrono::steady_clock::now();
        const auto warm = ps2_backend::verify_incremental_file(argv[2], baseline.sha256, cold.stamp);
        const auto finished = std::chrono::steady_clock::now();
        const auto ms = [](auto duration)
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
        };
        const auto observation = [](const ps2_backend::s_ntfs_observation& detail)
        {
            return ps2_backend::t_json{{"status", detail.status},
                {"win32_error", detail.win32_error}, {"record_version", detail.record_version},
                {"volume_method", detail.volume_method}, {"volume_attempts", detail.volume_attempts}};
        };
        std::cout << ps2_backend::t_json{
            {"schema", "ps2-ntfs-probe-v1"}, {"size", baseline.size},
            {"sha256", baseline.sha256}, {"checkpoint_available", cold.stamp.has_value()},
            {"warm_reused", warm.reused}, {"full_hash_ms", ms(hashed - started)},
            {"checkpoint_ms", ms(checkpointed - hashed)}, {"warm_check_ms", ms(finished - checkpointed)},
            {"cold_before", observation(cold.before)}, {"cold_after", observation(cold.after)},
            {"warm_before", observation(warm.before)}, {"warm_after", observation(warm.after)}
        }.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int probe_ntfs_inventory(int argc, t_cli_char** argv)
    {
        // Compare the same flat inventory using the actual bounded
        // parallel verifier. Never load or publish a proof, nor
        // make a generation admission decision from these hashes.
        const auto minimum_checkpoint_bytes = argc == 4 ?
            parse_number(argv[3], e_numeric_limit::checkpoint_bytes) : 0u;
        const auto root = std::filesystem::absolute(argv[2]).lexically_normal();
        std::vector<std::filesystem::path> paths;
        for (const auto& entry : std::filesystem::directory_iterator(root))
        {
            const auto ext = entry.path().extension();
            if (ext == ".ll" || ext == ".obj" || ext == ".o")
            {
                paths.push_back(entry.path());
            }
        }
        if (paths.empty())
        {
            throw std::runtime_error("no IR or object files in diagnostic directory");
        }
        std::sort(paths.begin(), paths.end());
        const auto started = std::chrono::steady_clock::now();
        const auto baseline = ps2_backend::digest_regular_files(paths);
        const auto hashed = std::chrono::steady_clock::now();
        std::vector<ps2_backend::s_expected_file> expected;
        expected.reserve(paths.size());
        std::uint64_t bytes{}, candidate_bytes{};
        std::size_t candidate_files{};
        for (std::size_t i = 0; i < paths.size(); ++i)
        {
            expected.push_back({paths[i], baseline[i].sha256});
            bytes += baseline[i].size;
            if (baseline[i].size >= minimum_checkpoint_bytes)
            {
                candidate_bytes += baseline[i].size;
                ++candidate_files;
            }
        }
        ps2_backend::c_incremental_inventory inventory({}, std::string(64, '0'));
        const auto cold_started = std::chrono::steady_clock::now();
        const auto cold = inventory.verify(expected, minimum_checkpoint_bytes);
        const auto checkpointed = std::chrono::steady_clock::now();
        const auto warm = inventory.verify(expected, minimum_checkpoint_bytes);
        const auto finished = std::chrono::steady_clock::now();
        if (inventory.publish())
        {
            throw std::runtime_error("diagnostic inventory must not publish");
        }
        for (std::size_t i = 0; i < baseline.size(); ++i)
        {
            if (cold.digests[i].sha256 != baseline[i].sha256 ||
                warm.digests[i].sha256 != baseline[i].sha256 ||
                cold.digests[i].size != baseline[i].size ||
                warm.digests[i].size != baseline[i].size)
            {
                throw std::runtime_error("diagnostic inventory digest differs");
            }
        }
        const auto ms = [](auto duration)
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
        };
        const auto counts = [](const ps2_backend::s_inventory_verification& result)
        {
            return ps2_backend::t_json{{"reused", result.reused},
                {"hashed", result.hashed}, {"checkpointed", result.checkpointed}};
        };
        std::cout << ps2_backend::t_json{
            {"schema", "ps2-ntfs-inventory-probe-v1"}, {"files", paths.size()},
            {"bytes", bytes}, {"minimum_checkpoint_bytes", minimum_checkpoint_bytes},
            {"candidate_files", candidate_files}, {"candidate_bytes", candidate_bytes},
            {"full_hash_ms", ms(hashed - started)},
            {"checkpoint_ms", ms(checkpointed - cold_started)},
            {"warm_check_ms", ms(finished - checkpointed)},
            {"cold", counts(cold)}, {"warm", counts(warm)}
        }.dump() << '\n';
        return std::cout ? 0 : 1;
    }
}
