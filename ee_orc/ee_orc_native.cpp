#include "ee_orc_native.h"

#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
#include "ee_orc_pgo_training.h"
#endif

#include <llvm/ExecutionEngine/ObjectCache.h>
#include <llvm/ExecutionEngine/Orc/CompileUtils.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

// Windows x64 code generation inserts calls to the real CRT stack probe
// for large frames. Its special register ABI is supplied by the toolchain;
// never invoke it as a C function or replace it with an empty stub.
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
extern "C" void __chkstk(void);
#endif

namespace
{
constexpr size_t k_max_entries = 4096;
constexpr size_t k_max_ir_bytes = 16u * 1024u * 1024u;
constexpr size_t k_max_session_ir_bytes = 128u * 1024u * 1024u;

void set_error(char* buffer, size_t size, const std::string& text)
{
    if (buffer != nullptr && size != 0)
    {
        std::snprintf(buffer, size, "%s", text.c_str());
    }
}

bool identifier(llvm::StringRef name, llvm::StringRef prefix)
{
    return name.starts_with(prefix) && name.size() > prefix.size() &&
        name.size() <= 128 && std::all_of(name.begin(), name.end(), [](char c)
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_';
        });
}

std::string digest(llvm::StringRef bytes)
{
    const auto hash = llvm::SHA256::hash(llvm::ArrayRef<uint8_t>(
        reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const uint8_t byte : hash)
    {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 15]);
    }
    return result;
}

// Only locally generated relocatable objects are trusted. The caller
// namespaces this cache by the bridge binary and authenticated stage.
// Bind each object to its IR/target key and verify its payload before use.
class c_object_cache final : public llvm::ObjectCache
{
    std::filesystem::path m_root;
    static constexpr size_t k_header_bytes = 128;
    static constexpr size_t k_max_object_bytes = 32u * 1024u * 1024u;

    std::filesystem::path path(const llvm::Module* module) const
    {
        const auto& key = module->getModuleIdentifier();
        if (key.size() != 64 || !std::all_of(key.begin(), key.end(), [](char ch)
            {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
            }))
        {
            return {};
        }
        return m_root / (key + ".obj");
    }

public:
    size_t m_hits = 0;
    size_t m_misses = 0;
    size_t m_writes = 0;
    explicit c_object_cache(std::filesystem::path root) : m_root(std::move(root)) {}

    std::unique_ptr<llvm::MemoryBuffer> getObject(const llvm::Module* module) override
    {
        const auto file = path(module);
        std::error_code ec;
        if (!file.empty() && !std::filesystem::is_symlink(file, ec) &&
            std::filesystem::is_regular_file(file, ec))
        {
            const auto size = std::filesystem::file_size(file, ec);
            if (!ec && size > k_header_bytes && size <= k_header_bytes + k_max_object_bytes)
            {
                std::string bytes(static_cast<size_t>(size), '\0');
                std::ifstream input(file, std::ios::binary);
                input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                if (input && input.peek() == std::char_traits<char>::eof())
                {
                    const llvm::StringRef payload(bytes.data() + k_header_bytes,
                                                 bytes.size() - k_header_bytes);
                    if (llvm::StringRef(bytes.data(), 64) == module->getModuleIdentifier() &&
                        llvm::StringRef(bytes.data() + 64, 64) == digest(payload))
                    {
                        ++m_hits;
                        return llvm::MemoryBuffer::getMemBufferCopy(payload);
                    }
                }
            }
        }
        ++m_misses;
        return nullptr;
    }

    void notifyObjectCompiled(const llvm::Module* module, llvm::MemoryBufferRef object) override
    {
        const auto file = path(module);
        const auto bytes = object.getBuffer();
        if (file.empty() || bytes.empty() || bytes.size() > k_max_object_bytes)
        {
            return;
        }
        // A private directory is an atomic writer reservation. Never
        // overwrite an existing cache entry (even if corrupt), and never
        // expose a partly written object. A stale reservation is just a miss.
        auto pending = file;
        pending += ".pending";
        std::error_code ec;
        if (!std::filesystem::create_directory(pending, ec))
        {
            return;
        }
        const auto temporary = pending / "object";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << module->getModuleIdentifier() << digest(bytes);
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.close();
            if (output && !std::filesystem::exists(file, ec) &&
                !std::filesystem::is_symlink(file, ec))
            {
                ec.clear();
                std::filesystem::rename(temporary, file, ec);
                if (!ec)
                {
                    ++m_writes;
                }
            }
        }
        std::filesystem::remove(temporary, ec);
        std::filesystem::remove(pending, ec);
    }
};

struct s_entry
{
    std::string m_symbol;
    std::string m_ir;
    uintptr_t m_address;
    llvm::orc::ResourceTrackerSP m_tracker;
};
}

struct s_ee_orc_session
{
    // The compiler borrows the cache; destroy LLJIT before the cache.
    std::unique_ptr<c_object_cache> m_object_cache;
    std::string m_object_namespace;
#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
    // Counter storage outlives the JIT and its embedded counter addresses.
    ee_orc_pgo::t_records m_pgo_records;
    std::size_t m_pgo_counters = 0;
    bool m_pgo_training = false;
    bool m_pgo_failed = false;
#endif
    std::unique_ptr<llvm::orc::LLJIT> m_jit;
    std::unordered_map<std::string, uintptr_t> m_imports;
    std::unordered_map<uint32_t, s_entry> m_entries;
    size_t m_ir_bytes = 0;
    std::chrono::steady_clock::duration m_materialization{};
};

extern "C" s_ee_orc_session* ee_orc_create(
    unsigned opt, const s_ee_orc_import* imports, size_t count,
    char* error, size_t error_size)
{
    const auto cache = llvm::sys::Process::GetEnv("PS2_EE_ORC_OBJECT_CACHE");
    return ee_orc_create_cached(opt, imports, count,
        cache && !cache->empty() ? cache->c_str() : nullptr, error, error_size);
}

extern "C" s_ee_orc_session* ee_orc_create_cached(
    unsigned opt, const s_ee_orc_import* imports, size_t count, const char* directory,
    char* error, size_t error_size)
{
    set_error(error, error_size, "");
    if (opt > 1 || count > 256 || (count && imports == nullptr))
    {
        set_error(error, error_size, "invalid JIT configuration");
        return nullptr;
    }
    auto session = std::make_unique<s_ee_orc_session>();
    for (size_t i = 0; i < count; ++i)
    {
        if (imports[i].m_name == nullptr || imports[i].m_address == 0 ||
            !identifier(imports[i].m_name, "ee_") ||
            !session->m_imports.emplace(imports[i].m_name, imports[i].m_address).second)
        {
            set_error(error, error_size, "invalid or duplicate EE helper binding");
            return nullptr;
        }
    }
    if (llvm::InitializeNativeTarget() || llvm::InitializeNativeTargetAsmPrinter())
    {
        set_error(error, error_size, "LLVM native target initialization failed");
        return nullptr;
    }
    auto target = llvm::orc::JITTargetMachineBuilder::detectHost();
    if (!target)
    {
        set_error(error, error_size, llvm::toString(target.takeError()));
        return nullptr;
    }
    target->setCodeGenOptLevel(opt ? llvm::CodeGenOptLevel::Less : llvm::CodeGenOptLevel::None);
    llvm::orc::LLJITBuilder builder;
    if (directory != nullptr)
    {
        const std::filesystem::path root(directory);
        std::error_code ec;
        if (!root.is_absolute() || !std::filesystem::is_directory(root, ec) ||
            std::filesystem::canonical(root, ec) != root || ec)
        {
            set_error(error, error_size, "invalid native object cache directory");
            return nullptr;
        }
        session->m_object_cache = std::make_unique<c_object_cache>(root);
        session->m_object_namespace = std::string("ee-orc-object-v1\n") +
            LLVM_VERSION_STRING + "\n" + target->getTargetTriple().str() + "\n" +
            target->getCPU() + "\n" + target->getFeatures().getString() + "\n" +
            std::to_string(opt) + "\n";
        auto* cache = session->m_object_cache.get();
        builder.setCompileFunctionCreator([cache](llvm::orc::JITTargetMachineBuilder jtmb)
            -> llvm::Expected<std::unique_ptr<llvm::orc::IRCompileLayer::IRCompiler>>
        {
            return std::make_unique<llvm::orc::ConcurrentIRCompiler>(std::move(jtmb), cache);
        });
    }
    auto jit = builder.setJITTargetMachineBuilder(std::move(*target))
        .setLinkProcessSymbolsByDefault(false)
        .setPlatformSetUp(llvm::orc::setUpInactivePlatform)
        .create();
    if (!jit)
    {
        set_error(error, error_size, llvm::toString(jit.takeError()));
        return nullptr;
    }
    session->m_jit = std::move(*jit);
    llvm::orc::SymbolMap symbols;
    for (const auto& [name, address] : session->m_imports)
    {
        symbols[session->m_jit->mangleAndIntern(name)] = llvm::orc::ExecutorSymbolDef(
            llvm::orc::ExecutorAddr(address), llvm::JITSymbolFlags::Exported |
            llvm::JITSymbolFlags::Callable);
    }
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    // Backend-generated symbol, deliberately absent from m_imports:
    // guest IR cannot directly declare/call this special-ABI routine.
    symbols[session->m_jit->mangleAndIntern("__chkstk")] = llvm::orc::ExecutorSymbolDef(
        llvm::orc::ExecutorAddr(reinterpret_cast<uintptr_t>(&__chkstk)),
        llvm::JITSymbolFlags::Exported | llvm::JITSymbolFlags::Callable);
#endif
    if (!symbols.empty())
    {
        if (auto failure = session->m_jit->getMainJITDylib().define(
                llvm::orc::absoluteSymbols(std::move(symbols))))
        {
            set_error(error, error_size, llvm::toString(std::move(failure)));
            return nullptr;
        }
    }
    return session.release();
}

#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
extern "C" s_ee_orc_session* ee_orc_create_training(
    unsigned opt, const s_ee_orc_import* imports, size_t count,
    char* error, size_t error_size)
{
    // Training embeds session-specific counter addresses, so object
    // caching is forbidden even if the inherited cache path is set.
    auto* session = ee_orc_create_cached(opt, imports, count, nullptr, error, error_size);
    if (session)
    {
        session->m_pgo_training = true;
    }
    return session;
}

extern "C" int ee_orc_write_training_profile(s_ee_orc_session* session,
    const char* path, char* error, size_t error_size)
{
    set_error(error, error_size, "");
    if (!session || !session->m_pgo_training || session->m_pgo_failed ||
        session->m_pgo_records.empty() || !path || !*path)
    {
        set_error(error, error_size, "no complete ORC training session");
        return 0;
    }
    std::string diagnostic;
    const bool written = ee_orc_pgo::write_profile(session->m_pgo_records, path, diagnostic);
    set_error(error, error_size, diagnostic);
    return written ? 1 : 0;
}
#endif

extern "C" uintptr_t ee_orc_compile(
    s_ee_orc_session* session, uint32_t pc, const char* symbol,
    const char* ir, size_t ir_size, char* error, size_t error_size)
{
    set_error(error, error_size, "");
    if (session == nullptr || !pc || (pc & 3) || symbol == nullptr ||
        (!identifier(symbol, "ee_fn_") && !identifier(symbol, "guest_")) ||
        ir == nullptr || !ir_size || ir_size > k_max_ir_bytes)
    {
        set_error(error, error_size, "invalid JIT entry");
        return 0;
    }
    if (const auto it = session->m_entries.find(pc); it != session->m_entries.end())
    {
        if (it->second.m_symbol != symbol || it->second.m_ir != std::string_view(ir, ir_size))
        {
            set_error(error, error_size, "JIT entry identity changed");
            return 0;
        }
        return it->second.m_address;
    }
    if (session->m_entries.size() >= k_max_entries ||
        ir_size > k_max_session_ir_bytes - session->m_ir_bytes)
    {
        set_error(error, error_size, "JIT session input budget exhausted");
        return 0;
    }
    for (const auto& [other_pc, entry] : session->m_entries)
    {
        (void)other_pc;
        if (entry.m_symbol == symbol)
        {
            set_error(error, error_size, "duplicate guest symbol");
            return 0;
        }
    }
    const auto started = std::chrono::steady_clock::now();
    auto context = std::make_unique<llvm::LLVMContext>();
    llvm::SMDiagnostic diagnostic;
    auto buffer = llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(ir, ir_size));
    auto module = llvm::parseIR(buffer->getMemBufferRef(), diagnostic, *context);
    if (!module)
    {
        std::string message;
        llvm::raw_string_ostream stream(message);
        diagnostic.print("ee_orc", stream);
        stream.flush();
        set_error(error, error_size, message);
        return 0;
    }
    module->setTargetTriple(session->m_jit->getTargetTriple());
    module->setDataLayout(session->m_jit->getDataLayout());
    std::string verification;
    llvm::raw_string_ostream verify_stream(verification);
    if (llvm::verifyModule(*module, &verify_stream))
    {
        verify_stream.flush();
        set_error(error, error_size, verification);
        return 0;
    }
    const auto* guest = module->getFunction(symbol);
    if (guest == nullptr || guest->isDeclaration() || !guest->hasExternalLinkage() ||
        guest->getCallingConv() != llvm::CallingConv::C || guest->isVarArg() ||
        guest->arg_size() != 2 || !guest->getReturnType()->isIntegerTy(32) ||
        !guest->getFunctionType()->getParamType(0)->isPointerTy() ||
        !guest->getFunctionType()->getParamType(1)->isPointerTy() ||
        !module->alias_empty() || !module->ifunc_empty() || !module->getModuleInlineAsm().empty())
    {
        set_error(error, error_size, "unsupported guest entry ABI or module");
        return 0;
    }
    for (const auto& global : module->globals())
    {
        if (global.isDeclaration() || !global.hasLocalLinkage() || !global.isConstant())
        {
            set_error(error, error_size, "unsupported global");
            return 0;
        }
    }
    for (const auto& function : *module)
    {
        if (function.isDeclaration())
        {
            if (!function.isIntrinsic() && !function.use_empty() &&
                !session->m_imports.contains(function.getName().str()))
            {
                set_error(error, error_size, "unbound EE helper: " + function.getName().str());
                return 0;
            }
        }
        else if (&function != guest && !function.hasLocalLinkage())
        {
            set_error(error, error_size, "unexpected external definition");
            return 0;
        }
    }
#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
    if (session->m_pgo_training)
    {
        std::string diagnostic;
        if (session->m_pgo_failed || !ee_orc_pgo::instrument(*module,
            session->m_pgo_records, session->m_pgo_counters, diagnostic))
        {
            session->m_pgo_failed = true;
            set_error(error, error_size, "ORC training instrumentation refused: " + diagnostic);
            return 0;
        }
        // Remain failed until the instrumented module has materialized.
        // On failure retain storage until session destruction.
        session->m_pgo_failed = true;
    }
#endif
    if (session->m_object_cache)
    {
        const std::string key = session->m_object_namespace +
            session->m_jit->getDataLayout().getStringRepresentation() + "\n" +
            symbol + "\n" + std::string(ir, ir_size);
        module->setModuleIdentifier(digest(key));
    }
    auto tracker = session->m_jit->getMainJITDylib().createResourceTracker();
    if (auto failure = session->m_jit->addIRModule(
            tracker, llvm::orc::ThreadSafeModule(std::move(module), std::move(context))))
    {
        set_error(error, error_size, llvm::toString(std::move(failure)));
        llvm::consumeError(tracker->remove());
        return 0;
    }
    auto address = session->m_jit->lookup(symbol);
    if (!address)
    {
        set_error(error, error_size, llvm::toString(address.takeError()));
        llvm::consumeError(tracker->remove());
        return 0;
    }
    const uintptr_t value = static_cast<uintptr_t>(address->getValue());
    session->m_entries.emplace(pc, s_entry{symbol, std::string(ir, ir_size), value, tracker});
#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
    if (session->m_pgo_training)
    {
        session->m_pgo_failed = false;
    }
#endif
    session->m_ir_bytes += ir_size;
    session->m_materialization += std::chrono::steady_clock::now() - started;
    return value;
}

extern "C" int ee_orc_cache_counts(const s_ee_orc_session* session,
    size_t* hits, size_t* misses, size_t* writes)
{
    if (session == nullptr || !session->m_object_cache ||
        hits == nullptr || misses == nullptr || writes == nullptr)
    {
        return 0;
    }
    *hits = session->m_object_cache->m_hits;
    *misses = session->m_object_cache->m_misses;
    *writes = session->m_object_cache->m_writes;
    return 1;
}

extern "C" void ee_orc_destroy(s_ee_orc_session* session)
{
    if (session != nullptr && session->m_object_cache)
    {
        const auto& cache = *session->m_object_cache;
        std::printf("EE ORC object cache: hits=%zu misses=%zu writes=%zu materialization_seconds=%.6f\n",
                    cache.m_hits, cache.m_misses, cache.m_writes,
                    std::chrono::duration<double>(session->m_materialization).count());
    }
    delete session;
}
