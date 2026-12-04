#include "ee_orc_native.h"

#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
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
    std::unique_ptr<llvm::orc::LLJIT> m_jit;
    std::unordered_map<std::string, uintptr_t> m_imports;
    std::unordered_map<uint32_t, s_entry> m_entries;
    size_t m_ir_bytes = 0;
};

extern "C" s_ee_orc_session* ee_orc_create(
    unsigned opt, const s_ee_orc_import* imports, size_t count,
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
    auto jit = llvm::orc::LLJITBuilder()
        .setJITTargetMachineBuilder(std::move(*target))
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
    session->m_ir_bytes += ir_size;
    return value;
}

extern "C" void ee_orc_destroy(s_ee_orc_session* session)
{
    delete session;
}
