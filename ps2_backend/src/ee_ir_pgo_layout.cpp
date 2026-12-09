#include "ps2_backend/ee_ir_pgo_layout.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"
#include "../../ee_orc/ee_ir_pgo_layout.h"

#include <llvm/IR/DataLayout.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/TargetParser/Triple.h>

#include <cstdint>
#include <stdexcept>
#include <string>

namespace ps2_backend
{
    t_json derive_ee_orc_ir_layout(std::string_view ir, std::string_view expected_sha256,
        std::string_view symbol, std::string_view target_triple, std::string_view data_layout)
    {
        using backend_detail::require;
        require(!ir.empty() && ir.size() <= 32u * 1024u * 1024u &&
            backend_detail::sha256_text(ir) == expected_sha256, "canonical ORC IR digest differs");
        require(!symbol.empty() && symbol.size() <= 4096u && symbol.find('\0') == symbol.npos &&
            !target_triple.empty() && target_triple.size() <= 256u &&
            target_triple.find('\0') == target_triple.npos && !data_layout.empty() &&
            data_layout.size() <= 4096u && data_layout.find('\0') == data_layout.npos,
            "invalid ORC layout identity");

        llvm::LLVMContext context;
        llvm::SMDiagnostic diagnostic;
        auto buffer = llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(ir.data(), ir.size()));
        auto module = llvm::parseIR(buffer->getMemBufferRef(), diagnostic, context);
        require(module != nullptr, "canonical ORC IR parse failed");
        auto layout = llvm::DataLayout::parse(llvm::StringRef(data_layout.data(), data_layout.size()));
        if (!layout)
        {
            throw std::runtime_error(llvm::toString(layout.takeError()));
        }
        module->setTargetTriple(llvm::Triple(llvm::StringRef(target_triple.data(), target_triple.size())));
        module->setDataLayout(*layout);
        require(module->getDataLayout().getPointerSizeInBits() == sizeof(std::uintptr_t) * 8u &&
            !llvm::verifyModule(*module), "canonical ORC IR verification failed");
        const auto* entry = module->getFunction(llvm::StringRef(symbol.data(), symbol.size()));
        require(entry != nullptr && !entry->isDeclaration() && entry->hasExternalLinkage(),
            "canonical ORC entry absent");
        ee_ir_pgo::t_layout records;
        std::string error;
        if (!ee_ir_pgo::generate_orc(*module, error) || !ee_ir_pgo::inspect_orc(*module, records, error))
        {
            throw std::runtime_error(error);
        }
        require(!llvm::verifyModule(*module), "instrumented ORC IR verification failed");
        require(records.contains(std::string(symbol)), "ORC entry lacks generated counters");

        t_json functions = t_json::array();
        for (const auto& [name, record] : records)
        {
            functions.push_back({{"name", name}, {"cfg_hash", record.cfg_hash},
                {"counter_count", record.counter_count}, {"value_site_counts", t_json::array({0u, 0u, 0u})}});
        }
        return {{"symbol", std::string(symbol)}, {"ir_sha256", std::string(expected_sha256)}, {"instrumented_ir_sha256", nullptr},
            {"functions", functions}};
    }
}
