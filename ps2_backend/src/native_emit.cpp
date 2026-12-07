#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <llvm/ADT/SmallVector.h>
#include <llvm/AsmParser/Parser.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        std::string llvm_version()
        {
            return std::to_string(LLVM_VERSION_MAJOR) + "." +
                std::to_string(LLVM_VERSION_MINOR) + "." + std::to_string(LLVM_VERSION_PATCH);
        }

        std::string host_features()
        {
            std::map<std::string, bool> sorted;
            for (const auto& feature : llvm::sys::getHostCPUFeatures())
            {
                sorted.emplace(feature.getKey().str(), feature.getValue());
            }
            std::string result;
            for (const auto& [name, enabled] : sorted)
            {
                if (!result.empty())
                {
                    result.push_back(',');
                }
                result.push_back(enabled ? '+' : '-');
                result += name;
            }
            return result;
        }

        void initialize_target()
        {
            static const bool initialized = []()
            {
                if (llvm::InitializeNativeTarget() || llvm::InitializeNativeTargetAsmPrinter())
                {
                    throw std::runtime_error("LLVM native target initialization failed");
                }
                return true;
            }();
            (void)initialized;
        }

        std::string hash_bytes(std::string_view bytes)
        {
            c_sha256 sha;
            sha.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
            return sha.finish();
        }

        void verify_module(llvm::Module& module)
        {
            std::string message;
            llvm::raw_string_ostream diagnostic(message);
            if (llvm::verifyModule(module, &diagnostic))
            {
                throw std::runtime_error("LLVM verification failed: " + diagnostic.str());
            }
        }

        void optimize_module(llvm::Module& module, llvm::TargetMachine& machine)
        {
            llvm::LoopAnalysisManager loops;
            llvm::FunctionAnalysisManager functions;
            llvm::CGSCCAnalysisManager cgscc;
            llvm::ModuleAnalysisManager modules;
            llvm::PassBuilder builder(&machine);
            builder.registerModuleAnalyses(modules);
            builder.registerCGSCCAnalyses(cgscc);
            builder.registerFunctionAnalyses(functions);
            builder.registerLoopAnalyses(loops);
            builder.crossRegisterProxies(loops, functions, cgscc, modules);
            auto passes = builder.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2);
            passes.run(module, modules);
            verify_module(module);
        }

        void write_file(const std::filesystem::path& path, std::string_view bytes)
        {
            std::ofstream stream(path, std::ios::binary | std::ios::out);
            if (!stream)
            {
                throw std::runtime_error("cannot open fresh emission output");
            }
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            stream.close();
            if (!stream)
            {
                throw std::runtime_error("native emission write failed");
            }
        }
    }

    std::set<std::uint32_t> ordinary_ir_dispatch_cases(const std::filesystem::path& input,
        std::string_view expected_sha256, std::string_view symbol, std::uint32_t entry)
    {
        const auto require = [](bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        };
        const auto digest = digest_regular_file(input);
        require(digest.sha256 == expected_sha256 && digest.size > 0 &&
            digest.size <= 16u * 1024u * 1024u, "ordinary cached IR identity differs");
        std::ifstream stream(input, std::ios::binary);
        std::string raw(static_cast<std::size_t>(digest.size), '\0');
        stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
        require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
            !stream.bad() && hash_bytes(raw) == expected_sha256, "ordinary cached IR changed during read");
        llvm::LLVMContext context;
        llvm::SMDiagnostic diagnostic;
        auto module = llvm::parseAssemblyString(raw, diagnostic, context);
        require(static_cast<bool>(module), "ordinary cached IR parse failed");
        verify_module(*module);
        const auto* function = module->getFunction(llvm::StringRef(symbol.data(), symbol.size()));
        require(function && !function->isDeclaration() && function->arg_size() == 2 &&
            function->getReturnType()->isIntegerTy(32), "ordinary cached IR function differs");
        const auto* selector = llvm::dyn_cast<llvm::SwitchInst>(function->getEntryBlock().getTerminator());
        require(selector && selector->getCondition()->getType()->isIntegerTy(32) &&
            selector->getDefaultDest()->getName() == "dispatch_unknown" &&
            selector->getNumCases() <= 65537u, "ordinary cached IR dispatch selector differs");
        std::set<std::uint32_t> cases;
        bool zero = false;
        for (const auto& item : selector->cases())
        {
            const auto pc = static_cast<std::uint32_t>(item.getCaseValue()->getZExtValue());
            auto label = item.getCaseSuccessor()->getName();
            require(label.consume_front("bb_0x"), "ordinary cached IR dispatch label differs");
            std::uint32_t target{};
            const auto parsed = std::from_chars(label.data(), label.data() + label.size(), target, 16);
            require(!label.empty() && parsed.ec == std::errc{} && parsed.ptr == label.data() + label.size() &&
                target == (pc == 0 ? entry : pc), "ordinary cached IR dispatch target differs");
            if (pc == 0)
            {
                require(!zero, "duplicate ordinary cached IR sentinel");
                zero = true;
            }
            else
            {
                require(cases.insert(pc).second, "duplicate ordinary cached IR dispatch case");
            }
        }
        require(zero && cases.contains(entry), "ordinary cached IR entry missing");
        return cases;
    }

    t_json native_target_identity()
    {
        initialize_target();
        const auto cpu = llvm::sys::getHostCPUName().str();
        const auto features = host_features();
        if (cpu.empty() || features.empty())
        {
            throw std::runtime_error("LLVM did not detect a native CPU/feature map");
        }
        return t_json{{"cpu", cpu}, {"features", features},
            {"triple", llvm::sys::getDefaultTargetTriple()}, {"llvm_version", llvm_version()}};
    }

    t_json verify_native_ir(const std::filesystem::path& input)
    {
        constexpr std::uint64_t max_module_bytes = 64u * 1024u * 1024u;
        constexpr std::uint64_t max_total_bytes = 16ull * 1024u * 1024u * 1024u;
        constexpr std::size_t max_modules = 100000;
        const auto root = std::filesystem::absolute(input).lexically_normal();
        if (std::filesystem::canonical(root) != root)
        {
            throw std::runtime_error("IR verification requires an ordinary input path");
        }
        const bool directory = std::filesystem::is_directory(root);
        const auto enumerate = [&]()
        {
            std::vector<std::filesystem::path> paths;
            if (directory)
            {
                for (const auto& entry : std::filesystem::directory_iterator(root))
                {
                    if (entry.path().extension() == ".ll")
                    {
                        if (paths.size() >= max_modules)
                        {
                            throw std::runtime_error("IR verification module limit exceeded");
                        }
                        paths.push_back(entry.path());
                    }
                }
                std::sort(paths.begin(), paths.end());
            }
            else if (root.extension() == ".ll")
            {
                paths.push_back(root);
            }
            if (paths.empty())
            {
                throw std::runtime_error("no textual LLVM IR modules");
            }
            return paths;
        };
        const auto paths = enumerate();
        std::vector<s_file_digest> digests;
        digests.reserve(paths.size());
        t_json modules = t_json::array();
        std::uint64_t total{};
        for (const auto& path : paths)
        {
            if (std::filesystem::file_size(path) > max_module_bytes)
            {
                throw std::runtime_error("IR verification module size limit exceeded");
            }
            const auto digest = digest_regular_file(path);
            if (digest.size == 0 || digest.size > max_module_bytes || digest.size > max_total_bytes - total)
            {
                throw std::runtime_error("IR verification input size limit exceeded");
            }
            std::ifstream stream(path, std::ios::binary);
            std::string raw(static_cast<std::size_t>(digest.size), '\0');
            stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            if (!stream || stream.peek() != std::char_traits<char>::eof() ||
                stream.bad() || hash_bytes(raw) != digest.sha256)
            {
                throw std::runtime_error("IR verification input changed during read");
            }
            const auto utf8 = path.filename().u8string();
            const std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
            llvm::LLVMContext context;
            llvm::SMDiagnostic diagnostic;
            auto module = llvm::parseAssemblyString(raw, diagnostic, context);
            if (!module)
            {
                std::string message;
                llvm::raw_string_ostream details(message);
                diagnostic.print("ps2_backend", details);
                throw std::runtime_error(name + ": LLVM parse failed: " + details.str());
            }
            try
            {
                verify_module(*module);
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(name + ": " + error.what());
            }
            total += digest.size;
            digests.push_back(digest);
            modules.push_back({{"name", name}, {"sha256", digest.sha256}, {"size_bytes", digest.size}});
        }
        if (enumerate() != paths)
        {
            throw std::runtime_error("IR verification inventory changed");
        }
        for (std::size_t index = 0; index < paths.size(); ++index)
        {
            const auto closing = digest_regular_file(paths[index]);
            if (closing.size != digests[index].size || closing.sha256 != digests[index].sha256)
            {
                throw std::runtime_error("IR verification input changed");
            }
        }
        return {{"schema", "ps2-native-ir-verification-v1"}, {"llvm_version", llvm_version()},
            {"module_count", paths.size()}, {"total_bytes", total}, {"modules", modules},
            {"runtime_launch_allowed", false}};
    }

    t_json emit_native_module(const std::filesystem::path& input,
                              const std::filesystem::path& output, unsigned profile)
    {
        if (profile > 5 || input.extension() != ".ll")
        {
            throw std::runtime_error("expected an LLVM IR module and profile 0-5");
        }
        const auto destination = std::filesystem::absolute(output).lexically_normal();
        if (std::filesystem::exists(destination) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(destination)) ||
            !std::filesystem::is_directory(destination.parent_path()) ||
            std::filesystem::canonical(destination.parent_path()) != destination.parent_path())
        {
            throw std::runtime_error("native emission requires a fresh directory with an ordinary parent");
        }
        const auto before = digest_regular_file(input);
        if (before.size == 0 || before.size > 64u * 1024u * 1024u)
        {
            throw std::runtime_error("LLVM module size exceeds inspection limit");
        }
        std::ifstream stream(input, std::ios::binary);
        std::string raw(static_cast<std::size_t>(before.size), '\0');
        stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
        if (!stream || stream.peek() != std::char_traits<char>::eof() ||
            stream.bad() || hash_bytes(raw) != before.sha256)
        {
            throw std::runtime_error("LLVM module changed during read");
        }
        stream.close();

        initialize_target();
        const auto triple_text = llvm::sys::getDefaultTargetTriple();
        const llvm::Triple triple(triple_text);
        const auto identity = profile == 5 ? native_target_identity() : t_json(nullptr);
        const auto cpu = profile == 5 ? json_text(identity.at("cpu")) : std::string{};
        const auto features = profile == 5 ? json_text(identity.at("features")) : std::string{};
        std::string error;
        const auto* target = llvm::TargetRegistry::lookupTarget(triple, error);
        if (target == nullptr)
        {
            throw std::runtime_error("LLVM target lookup failed: " + error);
        }
        const auto backend_opt = profile >= 4 ? 2u : profile;
        const llvm::TargetOptions target_options;
        std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
            triple, cpu, features, target_options, llvm::Reloc::PIC_, std::nullopt,
            static_cast<llvm::CodeGenOptLevel>(backend_opt)));
        if (!machine)
        {
            throw std::runtime_error("LLVM target machine creation failed");
        }

        llvm::LLVMContext context;
        llvm::SMDiagnostic diagnostic;
        auto module = llvm::parseAssemblyString(raw, diagnostic, context);
        if (!module)
        {
            std::string message;
            llvm::raw_string_ostream details(message);
            diagnostic.print("ps2_backend", details);
            throw std::runtime_error("LLVM parse failed: " + details.str());
        }
        verify_module(*module);
        module->setTargetTriple(triple);
        module->setDataLayout(machine->createDataLayout());
        verify_module(*module);

        // Preserve the existing selective VU0 FMAC O2 profile policy.
        const std::regex fmac(R"(\bcall i32 @ee_vu0_ir_fmac_s[0-9][^\s(]*\()");
        const bool use_pipeline = profile == 4 ||
            (profile == 5 && std::regex_search(raw, fmac));
        if (use_pipeline)
        {
            optimize_module(*module, *machine);
        }
        std::vector<std::string> symbols;
        for (const auto& function : *module)
        {
            if (!function.isDeclaration())
            {
                symbols.push_back(function.getName().str());
            }
        }
        llvm::SmallVector<char, 0> object;
        llvm::raw_svector_ostream object_stream(object);
        llvm::legacy::PassManager passes;
        if (machine->addPassesToEmitFile(passes, object_stream, nullptr,
            llvm::CodeGenFileType::ObjectFile, false))
        {
            throw std::runtime_error("LLVM object emission unavailable");
        }
        passes.run(*module);
        const std::string_view bytes(object.data(), object.size());
        if (bytes.empty() || digest_regular_file(input).sha256 != before.sha256)
        {
            throw std::runtime_error("empty object or changed IR input");
        }
        const auto name = input.stem().u8string();
        const auto object_name = std::filesystem::path(name + u8".o");
        const auto object_utf8 = object_name.u8string();
        const std::string filename(reinterpret_cast<const char*>(object_utf8.data()), object_utf8.size());
        const t_json pipeline = profile == 4 ? t_json("llvm-default-O2-v1") :
            profile == 5 ? t_json("llvm-vu0-fmac-selective-O2-v1") : t_json(nullptr);
        const t_json receipt{{"schema", "ps2-native-module-emission-v1"},
            {"emitter", "llvm-cpp-sdk"}, {"llvm_version", llvm_version()},
            {"target_triple", triple_text}, {"native_target", identity},
            {"optimization_level", profile}, {"backend_optimization_level", backend_opt},
            {"ir_pipeline", pipeline}, {"pipeline_applied", use_pipeline},
            {"ir_sha256", before.sha256}, {"object", filename}, {"size_bytes", bytes.size()},
            {"sha256", hash_bytes(bytes)}, {"defined_symbols", symbols},
            {"runtime_launch_allowed", false}};

        // No production cache is touched. Only create the final directory
        // after the complete module has been emitted and authenticated.
        if (!std::filesystem::create_directory(destination))
        {
            throw std::runtime_error("native emission destination appeared");
        }
        const auto object_path = destination / object_name;
        const auto receipt_path = destination / "native-emission.json";
        try
        {
            write_file(object_path, bytes);
            if (digest_regular_file(object_path).sha256 != json_text(receipt.at("sha256")) ||
                digest_regular_file(input).sha256 != before.sha256)
            {
                throw std::runtime_error("native emission integrity check failed");
            }
            write_file(receipt_path, receipt.dump(2) + "\n");
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(receipt_path, ignored);
            std::filesystem::remove(object_path, ignored);
            std::filesystem::remove(destination, ignored);
            throw;
        }
        return receipt;
    }
}
