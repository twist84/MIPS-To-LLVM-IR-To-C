#pragma once

#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/ProfileData/InstrProfWriter.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Transforms/Instrumentation/PGOInstrumentation.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ee_orc_pgo
{
    // The vector buffers stay at stable addresses until LLJIT is destroyed.
    // Export is only permitted once guest execution has stopped. This probe
    // collects edge counters, not indirect-call/value profiling.
    using t_key = std::pair<std::string, std::uint64_t>;
    using t_records = std::map<t_key, std::vector<std::uint64_t>>;
    constexpr std::size_t k_max_counters = 4u * 1024u * 1024u;

    inline bool instrument(llvm::Module& module, t_records& records, std::size_t& total,
        std::string& error)
    {
        if (module.getDataLayout().getPointerSizeInBits() != sizeof(std::uintptr_t) * 8u)
        {
            error = "ORC PGO requires the native pointer width";
            return false;
        }
        // Reject profiling intrinsics in the caller's input. Only the
        // trusted pass below is allowed to introduce counter operations.
        for (const auto& function : module)
        {
            for (const auto& instruction : llvm::instructions(function))
            {
                if (llvm::isa<llvm::InstrProfInstBase>(instruction))
                {
                    error = "preinstrumented ORC PGO input refused";
                    return false;
                }
            }
        }
        llvm::LoopAnalysisManager loops;
        llvm::FunctionAnalysisManager functions;
        llvm::CGSCCAnalysisManager cgscc;
        llvm::ModuleAnalysisManager modules;
        llvm::PassBuilder builder;
        builder.registerModuleAnalyses(modules);
        builder.registerCGSCCAnalyses(cgscc);
        builder.registerFunctionAnalyses(functions);
        builder.registerLoopAnalyses(loops);
        builder.crossRegisterProxies(loops, functions, cgscc, modules);
        llvm::ModulePassManager pipeline;
        pipeline.addPass(llvm::PGOInstrumentationGen());
        pipeline.run(module, modules);

        t_records pending;
        std::size_t added = 0;
        std::vector<llvm::Instruction*> erase;
        for (auto& function : module)
        {
            for (auto& instruction : llvm::instructions(function))
            {
                if (auto* increment = llvm::dyn_cast<llvm::InstrProfIncrementInst>(&instruction))
                {
                    const auto name = llvm::getPGOFuncNameVarInitializer(increment->getName()).str();
                    const t_key key{name, increment->getHash()->getZExtValue()};
                    const auto count = increment->getNumCounters()->getZExtValue();
                    const auto index = increment->getIndex()->getZExtValue();
                    if (name.empty() || count == 0 || count > k_max_counters ||
                        index >= count || records.contains(key))
                    {
                        error = "invalid or duplicate ORC PGO counter identity";
                        return false;
                    }
                    auto position = pending.find(key);
                    if (position == pending.end())
                    {
                        if (count > k_max_counters - total - added)
                        {
                            error = "ORC PGO counter budget exceeded";
                            return false;
                        }
                        position = pending.emplace(key, std::vector<std::uint64_t>(
                            static_cast<std::size_t>(count), 0)).first;
                        added += static_cast<std::size_t>(count);
                    }
                    auto& counters = position->second;
                    if (counters.size() != count)
                    {
                        error = "ORC PGO counter count differs";
                        return false;
                    }
                    llvm::IRBuilder<> ir(increment);
                    auto* pointer = llvm::ConstantExpr::getIntToPtr(
                        llvm::ConstantInt::get(ir.getIntNTy(sizeof(std::uintptr_t) * 8u),
                            reinterpret_cast<std::uintptr_t>(&counters[static_cast<std::size_t>(index)])),
                        ir.getPtrTy());
                    ir.CreateAtomicRMW(llvm::AtomicRMWInst::Add, pointer, increment->getStep(),
                        llvm::MaybeAlign(alignof(std::uint64_t)), llvm::AtomicOrdering::Monotonic);
                    erase.push_back(increment);
                }
                else if (llvm::isa<llvm::InstrProfValueProfileInst>(instruction))
                {
                    // This counter-only experiment intentionally omits value records.
                    erase.push_back(&instruction);
                }
                else if (llvm::isa<llvm::InstrProfInstBase>(instruction))
                {
                    error = "unsupported ORC PGO instrumentation intrinsic";
                    return false;
                }
            }
        }
        if (pending.empty())
        {
            error = "ORC PGO produced no counters";
            return false;
        }
        for (auto* instruction : erase)
        {
            instruction->eraseFromParent();
        }
        llvm::raw_string_ostream diagnostic(error);
        if (llvm::verifyModule(module, &diagnostic))
        {
            diagnostic.flush();
            return false;
        }
        // Map node transfer preserves buffers and their addresses.
        records.merge(pending);
        total += added;
        return true;
    }

    inline bool write_profile(const t_records& records, const char* path, std::string& error)
    {
        llvm::InstrProfWriter writer;
        if (auto failure = writer.mergeProfileKind(llvm::InstrProfKind::IRInstrumentation))
        {
            error = llvm::toString(std::move(failure));
            return false;
        }
        for (const auto& [key, counters] : records)
        {
            writer.addRecord(llvm::NamedInstrProfRecord(key.first, key.second, counters),
                [&](llvm::Error warning)
                {
                    error += llvm::toString(std::move(warning));
                });
        }
        if (!error.empty())
        {
            return false;
        }
        std::error_code ec;
        llvm::raw_fd_ostream output(path, ec, llvm::sys::fs::CD_CreateNew);
        if (ec)
        {
            error = ec.message();
            return false;
        }
        if (auto failure = writer.write(output))
        {
            error = llvm::toString(std::move(failure));
        }
        output.close();
        if (output.has_error())
        {
            error += output.error().message();
            output.clear_error();
        }
        return error.empty();
    }
}
