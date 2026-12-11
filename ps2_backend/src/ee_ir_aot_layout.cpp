#include "ps2_backend/ee_ir_pgo_layout.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SourceMgr.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;

        // Audited against LLVM 22.1.8 InstrProfData.inc. Reject any
        // different struct arity or field types rather than guessing.
        enum e_data_field
        {
            k_name_ref = 0,
            k_func_hash = 1,
            k_counter_ptr = 2,
            k_counter_count = 6,
            k_value_sites = 7,
            k_bitmap_bytes = 8,
            k_field_count = 9
        };

        std::uint64_t integer(const llvm::Constant* value, unsigned width)
        {
            const auto* number = llvm::dyn_cast_or_null<llvm::ConstantInt>(value);
            require(number != nullptr && number->getBitWidth() == width,
                "invalid Clang profile descriptor integer");
            return number->getZExtValue();
        }

        const llvm::GlobalVariable* pointer_global(const llvm::Value* value)
        {
            const auto* expression = llvm::dyn_cast<llvm::ConstantExpr>(value);
            if (!expression || expression->getOpcode() != llvm::Instruction::PtrToInt)
            {
                return nullptr;
            }
            return llvm::dyn_cast<llvm::GlobalVariable>(expression->getOperand(0)->stripPointerCasts());
        }
    }

    t_json derive_ee_aot_ir_layout(std::string_view ir, std::string_view lowered_sha256,
        std::string_view canonical_sha256, std::string_view symbol)
    {
        require(!ir.empty() && ir.size() <= 128u * 1024u * 1024u &&
            backend_detail::sha256_text(ir) == lowered_sha256, "lowered AOT IR digest differs");
        require(canonical_sha256.size() == 64u &&
            std::ranges::all_of(canonical_sha256, [](char ch)
            {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
            }) && !symbol.empty() && symbol.size() <= 4096u, "invalid canonical AOT identity");

        llvm::LLVMContext context;
        llvm::SMDiagnostic diagnostic;
        auto buffer = llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(ir.data(), ir.size()));
        auto module = llvm::parseIR(buffer->getMemBufferRef(), diagnostic, context);
        require(module != nullptr && !llvm::verifyModule(*module), "lowered AOT IR verification failed");
        const auto* entry = module->getFunction(llvm::StringRef(symbol.data(), symbol.size()));
        require(entry != nullptr && !entry->isDeclaration() && entry->hasExternalLinkage(),
            "lowered AOT entry absent");
        const auto* names = module->getNamedGlobal(llvm::getInstrProfNamesVarName());
        const auto* encoded = names && names->hasInitializer()
            ? llvm::dyn_cast<llvm::ConstantDataArray>(names->getInitializer()) : nullptr;
        require(encoded != nullptr && encoded->isString() && encoded->getNumElements() <= 16u * 1024u * 1024u,
            "missing Clang profile name table");

        std::map<std::uint64_t, std::string> by_hash;
        if (auto error = llvm::readAndDecodeStrings(encoded->getAsString(), [&](llvm::StringRef name) -> llvm::Error
        {
            const auto hash = llvm::IndexedInstrProf::ComputeHash(name);
            if (name.empty() || name.size() > 4096u || by_hash.size() >= 100000u ||
                !by_hash.emplace(hash, name.str()).second)
            {
                return llvm::createStringError(llvm::inconvertibleErrorCode(),
                    "invalid or duplicate Clang profile name");
            }
            return llvm::Error::success();
        }))
        {
            throw std::runtime_error(llvm::toString(std::move(error)));
        }

        std::map<std::string, t_json> records;
        std::set<const llvm::GlobalVariable*> counters;
        std::uint64_t total = 0;
        constexpr std::uint64_t budget = 64u * 1024u * 1024u;
        for (const auto& global : module->globals())
        {
            if (!global.getName().starts_with(llvm::getInstrProfDataVarPrefix()))
            {
                continue;
            }
            const auto* data = global.hasInitializer()
                ? llvm::dyn_cast<llvm::ConstantStruct>(global.getInitializer()) : nullptr;
            require(data != nullptr && data->getNumOperands() == k_field_count,
                "unsupported LLVM 22 Clang profile descriptor");
            const auto name = by_hash.find(integer(data->getOperand(k_name_ref), 64));
            require(name != by_hash.end(), "unknown Clang profile name hash");
            const auto cfg = integer(data->getOperand(k_func_hash), 64);
            const auto count = integer(data->getOperand(k_counter_count), 32);
            require(count > 0 && count <= budget - total &&
                integer(data->getOperand(k_bitmap_bytes), 32) == 0, "unsupported Clang counter layout");
            const auto* relative = llvm::dyn_cast<llvm::ConstantExpr>(data->getOperand(k_counter_ptr));
            require(relative != nullptr && relative->getOpcode() == llvm::Instruction::Sub &&
                pointer_global(relative->getOperand(1)) == &global, "unsupported Clang counter reference");
            const auto* counter = pointer_global(relative->getOperand(0));
            const auto* array = counter ? llvm::dyn_cast<llvm::ArrayType>(counter->getValueType()) : nullptr;
            require(counter != nullptr && counter->getName().starts_with(llvm::getInstrProfCountersVarPrefix()) &&
                array != nullptr && array->getElementType()->isIntegerTy(64) &&
                array->getNumElements() == count && counter->hasInitializer() &&
                counter->getInitializer()->isNullValue() && counters.insert(counter).second,
                "Clang counter allocation differs");

            const auto* sites = data->getOperand(k_value_sites);
            const auto* site_type = llvm::dyn_cast<llvm::ArrayType>(sites->getType());
            require(site_type != nullptr && site_type->getNumElements() == llvm::IPVK_Last + 1u &&
                site_type->getElementType()->isIntegerTy(16), "unsupported Clang value-site layout");
            t_json value_sites = t_json::array();
            for (unsigned index = 0; index <= llvm::IPVK_Last; ++index)
            {
                value_sites.push_back(integer(sites->getAggregateElement(index), 16));
            }
            require(records.emplace(name->second, t_json{{"name", name->second}, {"cfg_hash", cfg},
                {"counter_count", count}, {"value_site_counts", value_sites}}).second,
                "duplicate Clang profile descriptor");
            total += count;
        }
        for (const auto& global : module->globals())
        {
            if (global.getName().starts_with(llvm::getInstrProfCountersVarPrefix()))
            {
                require(counters.contains(&global), "unowned Clang counter allocation");
            }
        }
        require(records.contains(std::string(symbol)) && records.size() == by_hash.size(),
            "incomplete Clang profile descriptor inventory");
        t_json functions = t_json::array();
        for (const auto& [name, record] : records)
        {
            (void)name;
            functions.push_back(record);
        }
        return {{"symbol", std::string(symbol)}, {"ir_sha256", std::string(canonical_sha256)},
            {"instrumented_ir_sha256", std::string(lowered_sha256)}, {"functions", functions}};
    }
}
