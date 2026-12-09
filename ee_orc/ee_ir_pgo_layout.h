#pragma once

#include <llvm/IR/Constants.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/Transforms/Instrumentation/PGOInstrumentation.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace ee_ir_pgo
{
    constexpr std::size_t k_max_orc_counters = 4u * 1024u * 1024u;

    struct s_counter_layout
    {
        std::uint64_t cfg_hash{};
        std::size_t counter_count{};
        std::set<std::size_t> indices;
    };

    using t_layout = std::map<std::string, s_counter_layout>;

    // Exactly the direct ORC instrumentation pipeline. It operates on a
    // caller-owned module after target selection and input verification.
    inline bool generate_orc(llvm::Module& module, std::string& error)
    {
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
        constexpr auto version_name = "__llvm_profile_raw_version";
        if (module.getNamedValue(version_name))
        {
            error = "preexisting ORC PGO runtime marker refused";
            return false;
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
        auto* version = module.getNamedGlobal(version_name);
        if (!version || !version->use_empty())
        {
            error = "unexpected ORC PGO raw-runtime marker";
            return false;
        }
        version->eraseFromParent();
        return true;
    }

    // Inspect the generated intrinsics before lowering, without reading
    // training counters or using any profile record as an expected layout.
    inline bool inspect_orc(const llvm::Module& module, t_layout& result, std::string& error)
    {
        t_layout pending;
        std::size_t total = 0;
        for (const auto& function : module)
        {
            for (const auto& instruction : llvm::instructions(function))
            {
                if (const auto* increment = llvm::dyn_cast<llvm::InstrProfIncrementInst>(&instruction))
                {
                    const auto name = llvm::getPGOFuncNameVarInitializer(increment->getName()).str();
                    const auto hash = increment->getHash()->getZExtValue();
                    const auto count = increment->getNumCounters()->getZExtValue();
                    const auto index = increment->getIndex()->getZExtValue();
                    if (name.empty() || name.size() > 4096u || count == 0 ||
                        count > k_max_orc_counters || index >= count)
                    {
                        error = "invalid ORC PGO counter layout";
                        return false;
                    }
                    auto position = pending.find(name);
                    if (position == pending.end())
                    {
                        if (count > k_max_orc_counters - total)
                        {
                            error = "ORC PGO counter layout budget exceeded";
                            return false;
                        }
                        position = pending.emplace(name, s_counter_layout{hash,
                            static_cast<std::size_t>(count), {}}).first;
                        total += static_cast<std::size_t>(count);
                    }
                    auto& layout = position->second;
                    if (layout.cfg_hash != hash || layout.counter_count != count ||
                        !layout.indices.insert(static_cast<std::size_t>(index)).second)
                    {
                        error = "conflicting or duplicate ORC PGO counter layout";
                        return false;
                    }
                }
                else if (llvm::isa<llvm::InstrProfInstBase>(instruction) &&
                    !llvm::isa<llvm::InstrProfValueProfileInst>(instruction))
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
        for (const auto& [name, layout] : pending)
        {
            (void)name;
            if (layout.indices.size() != layout.counter_count)
            {
                error = "incomplete ORC PGO counter indices";
                return false;
            }
        }
        result.swap(pending);
        return true;
    }
}
