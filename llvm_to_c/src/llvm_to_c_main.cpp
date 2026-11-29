#include "llvm_to_c/c_backend.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/raw_ostream.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <string_view>

namespace
{
std::string type_category(const llvm::Type* type)
{
    if (type->isIntegerTy())
    {
        return "i" + std::to_string(type->getIntegerBitWidth());
    }
    if (type->isPointerTy())
    {
        return "ptr.as" + std::to_string(type->getPointerAddressSpace());
    }
    if (type->isVoidTy()) return "void";
    if (type->isFloatTy()) return "float";
    if (type->isDoubleTy()) return "double";
    if (type->isStructTy()) return "struct";
    if (type->isArrayTy()) return "array";
    if (const auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(type))
    {
        return "v" + std::to_string(vector->getNumElements()) + "." +
               type_category(vector->getElementType());
    }
    if (type->isVectorTy()) return "scalable_vector";
    return "other";
}
}

int main(int argc, char** argv)
{
    if (argc < 3 || (std::string_view(argv[1]) != "--inventory" && argc != 3))
    {
        std::cerr << "Usage: llvm_to_c input.ll output.c\n"
                  << "       llvm_to_c --inventory input.ll [input.bc ...]\n";
        return 2;
    }

    const bool inventory = std::string_view(argv[1]) == "--inventory";
    std::map<std::string, uint64_t> counts;
    for (int i = inventory ? 2 : 1; i < (inventory ? argc : 2); ++i)
    {
        llvm::LLVMContext context;
        llvm::SMDiagnostic diagnostic;
        auto module = llvm::parseIRFile(argv[i], diagnostic, context);
        if (!module)
        {
            diagnostic.print(argv[0], llvm::errs());
            return 1;
        }
        if (llvm::verifyModule(*module, &llvm::errs()))
        {
            return 1;
        }
        if (inventory)
        {
            ++counts["modules"];
            for (const auto& global : module->globals())
            {
                (void)global;
                ++counts["globals"];
            }
            for (const auto& function : *module)
            {
                ++counts[function.isDeclaration() ? "declarations" : "definitions"];
                for (const auto& block : function)
                {
                    for (const auto& inst : block)
                    {
                        ++counts[std::string("opcode.") + inst.getOpcodeName()];
                        ++counts["result." + type_category(inst.getType())];
                        if (const auto* gep = llvm::dyn_cast<llvm::GetElementPtrInst>(&inst))
                        {
                            ++counts["gep.source." + type_category(gep->getSourceElementType())];
                            ++counts["gep.indices." + std::to_string(gep->getNumIndices())];
                        }
                        if (const auto* alloca = llvm::dyn_cast<llvm::AllocaInst>(&inst))
                        {
                            ++counts["alloca.type." + type_category(alloca->getAllocatedType())];
                        }
                        if (const auto* call = llvm::dyn_cast<llvm::CallBase>(&inst))
                        {
                            const auto* callee = call->getCalledFunction();
                            ++counts[callee == nullptr ? "call.indirect" :
                                callee->isIntrinsic() ? "call.intrinsic." + callee->getName().str() :
                                "call.direct"];
                        }
                    }
                }
            }
            continue;
        }

        std::string source;
        std::string error;
        if (!llvm_to_c::emit_c(*module, source, error))
        {
            std::cerr << argv[i] << ": " << error << '\n';
            return 1;
        }
        // No file is opened before complete validation and lowering.
        std::error_code ec;
        if (std::filesystem::equivalent(argv[i], argv[2], ec))
        {
            std::cerr << "input and output must be different files\n";
            return 1;
        }
        std::ofstream output(argv[2], std::ios::binary | std::ios::trunc);
        output << source;
        output.close();
        if (!output)
        {
            std::cerr << "could not write output: " << argv[2] << '\n';
            return 1;
        }
    }
    if (inventory)
    {
        for (const auto& [key, count] : counts)
        {
            std::cout << key << '\t' << count << '\n';
        }
    }
    return 0;
}
