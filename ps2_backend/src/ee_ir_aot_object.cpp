#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/inventory.h"
#include "backend_detail.h"
#include "backend_input_detail.h"

#include <llvm/Object/ObjectFile.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/TargetParser/Triple.h>

#include <cstdint>
#include <stdexcept>
#include <string>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;

        template<typename t_value>
        t_value checked(llvm::Expected<t_value> result)
        {
            if (!result)
            {
                throw std::runtime_error(llvm::toString(result.takeError()));
            }
            return std::move(*result);
        }
    }

    t_json inspect_ee_aot_training_object(const std::filesystem::path& object,
        std::string_view expected_sha256, const t_json& layout, std::string_view triple)
    {
        const auto input = backend_detail::read_authenticated_input(object, "training object changed");
        require(input.sha256 == expected_sha256 && !input.bytes.empty(), "training object digest differs");
        const auto bytes = input.text();
        auto buffer = llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(bytes.data(), bytes.size()));
        const auto binary = checked(llvm::object::ObjectFile::createObjectFile(buffer->getMemBufferRef()));
        const llvm::Triple target(llvm::StringRef(triple.data(), triple.size()));
        const auto format = target.getObjectFormat();
        require(binary->isRelocatableObject() && binary->getArch() == llvm::Triple::x86_64 &&
            target.getArch() == llvm::Triple::x86_64 &&
            ((format == llvm::Triple::ELF && binary->isELF()) ||
                (format == llvm::Triple::COFF && binary->isCOFF())), "training object target differs");

        const auto count_section = llvm::getInstrProfSectionName(llvm::IPSK_cnts, format);
        const auto data_section = llvm::getInstrProfSectionName(llvm::IPSK_data, format);
        const auto name_section = llvm::getInstrProfSectionName(llvm::IPSK_name, format);
        const auto bitmap_section = llvm::getInstrProfSectionName(llvm::IPSK_bitmap, format);
        std::uint64_t expected_counters = 0;
        const auto& functions = json_array(layout.at("functions"));
        require(!functions.empty() && functions.size() <= 100000u, "invalid object layout inventory");
        for (const auto& function : functions)
        {
            const auto count = json_unsigned(function.at("counter_count"));
            require(count > 0 && count <= 64u * 1024u * 1024u - expected_counters,
                "training object counter budget exceeded");
            expected_counters += count;
        }
        std::uint64_t counter_bytes = 0;
        std::uint64_t data_bytes = 0;
        std::uint64_t name_bytes = 0;
        t_json sections = t_json::array();
        for (const auto& section : binary->sections())
        {
            const auto name = checked(section.getName());
            const auto size = section.getSize();
            if (name == bitmap_section)
            {
                require(size == 0, "unexpected training bitmap section");
            }
            if (name != count_section && name != data_section && name != name_section)
            {
                continue;
            }
            require(size > 0 && size <= input.bytes.size(), "invalid training profile section size");
            const auto content = checked(section.getContents());
            require(content.size() == size, "incomplete training profile section");
            if (name == count_section)
            {
                require(size % 8u == 0 && counter_bytes <= expected_counters * 8u &&
                    size <= expected_counters * 8u - counter_bytes, "training counter section size differs");
                for (const char byte : content)
                {
                    require(byte == 0, "nonzero initial training object counter");
                }
                counter_bytes += size;
            }
            else if (name == data_section)
            {
                data_bytes += size;
            }
            else
            {
                name_bytes += size;
            }
            sections.push_back({{"name", name.str()}, {"size", size}});
        }
        require(counter_bytes == expected_counters * 8u && data_bytes > 0 && name_bytes > 0,
            "training object profile sections missing or incomplete");

        const auto& entry = json_text(layout.at("symbol"));
        std::size_t definitions = 0;
        for (const auto& symbol : binary->symbols())
        {
            if (checked(symbol.getName()) != entry)
            {
                continue;
            }
            const auto flags = checked(symbol.getFlags());
            if ((flags & llvm::object::BasicSymbolRef::SF_Undefined) == 0)
            {
                require((flags & llvm::object::BasicSymbolRef::SF_Global) != 0 &&
                    checked(symbol.getSection()) != binary->section_end(), "training entry is not a defined global");
                ++definitions;
            }
        }
        require(definitions == 1u && digest_regular_file(object).sha256 == input.sha256,
            "training entry missing, duplicated or object changed");
        return {{"schema", "ps2-ee-ir-aot-object-observation-v1"}, {"object_sha256", input.sha256},
            {"symbol", entry}, {"target_triple", std::string(triple)}, {"counter_bytes", counter_bytes},
            {"data_bytes", data_bytes}, {"name_bytes", name_bytes}, {"sections", sections},
            {"runtime_launch_allowed", false}};
    }
}
