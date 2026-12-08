#include "llvm_to_c/c_backend.h"

#include "c_runtime_prelude.h"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/IR/Attributes.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace llvm_to_c
{
namespace
{
[[noreturn]] void reject(const std::string& message)
{
    throw std::runtime_error(message);
}

unsigned width(const llvm::Type* type)
{
    if (!type->isIntegerTy())
    {
        reject("only scalar integer values are supported");
    }
    const unsigned bits = type->getIntegerBitWidth();
    if (bits != 1u && bits != 4u && bits != 8u && bits != 16u && bits != 32u && bits != 64u && bits != 128u)
    {
        reject("unsupported integer width: " + std::to_string(bits));
    }
    return bits;
}

bool is_pointer(const llvm::Type* type)
{
    if (!type->isPointerTy())
    {
        return false;
    }
    if (type->getPointerAddressSpace() != 0u)
    {
        reject("nonzero pointer address space is unsupported");
    }
    return true;
}

const llvm::FixedVectorType* vector_type(const llvm::Type* type)
{
    const auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(type);
    if (vector == nullptr || (!vector->getElementType()->isIntegerTy() &&
                              !vector->getElementType()->isFloatTy()))
    {
        reject("unsupported vector type");
    }
    const auto bits = vector->getElementType()->isFloatTy() ? 32u : width(vector->getElementType());
    const auto lanes = vector->getNumElements();
    if ((bits != 1u && bits != 8u && bits != 16u && bits != 32u && bits != 64u) ||
        (lanes != 2u && lanes != 4u && lanes != 8u && lanes != 16u) ||
        (lanes * bits > 128u && !(lanes == 4u && bits == 64u) &&
         !(lanes == 8u && bits == 32u && vector->getElementType()->isIntegerTy())))
    {
        reject("unsupported vector shape");
    }
    return vector;
}

uint64_t storage_size(llvm::Type* type, const llvm::DataLayout& layout)
{
    if (type->isVectorTy())
    {
        const auto* vector = vector_type(type);
        const auto bits = vector->getElementType()->isFloatTy() ? 32u : width(vector->getElementType());
        const uint64_t total_bits = bits * vector->getNumElements();
        const uint64_t bytes = total_bits / 8u;
        if ((total_bits != 128u && total_bits != 256u) ||
            layout.getTypeStoreSize(type).getFixedValue() != bytes ||
            layout.getTypeAllocSize(type).getFixedValue() != bytes)
        {
            reject("unsupported vector memory layout");
        }
        return bytes;
    }
    const uint64_t expected = is_pointer(type) ? 8u :
        type->isFloatTy() ? 4u : type->isIntegerTy(1) ? 1u : width(type) / 8u;
    if (expected == 0u || layout.getTypeStoreSize(type).getFixedValue() != expected ||
        layout.getTypeAllocSize(type).getFixedValue() != expected)
    {
        reject("unsupported scalar memory layout");
    }
    return expected;
}

uint64_t gep_stride(llvm::Type* type, const llvm::DataLayout& layout)
{
    if (auto* array = llvm::dyn_cast<llvm::ArrayType>(type))
    {
        (void)gep_stride(array->getElementType(), layout);
    }
    else if (auto* structure = llvm::dyn_cast<llvm::StructType>(type))
    {
        if (structure->isOpaque() || structure->isPacked())
        {
            reject("unsupported packed or opaque GEP structure");
        }
        for (auto* member : structure->elements())
        {
            (void)gep_stride(member, layout);
        }
    }
    else
    {
        return storage_size(type, layout);
    }
    if (!type->isSized() || layout.getTypeAllocSize(type).isScalable())
    {
        reject("unsupported GEP storage layout");
    }
    return layout.getTypeAllocSize(type).getFixedValue();
}

std::string c_type(const llvm::Type* type)
{
    if (is_pointer(type))
    {
        return "void *";
    }
    if (type->isVoidTy())
    {
        return "void";
    }
    // Binary32 SSA is represented by its exact IEEE bit pattern, not
    // host floating point. No floating-point host ABI is implied.
    if (type->isFloatTy())
    {
        return "uint32_t";
    }
    const unsigned bits = width(type);
    if (bits == 128u)
    {
        return "llvm_to_c_u128";
    }
    return bits == 1u ? "bool" : bits == 4u ? "uint8_t" :
        "uint" + std::to_string(bits) + "_t";
}

std::string literal(uint64_t value)
{
    return "UINT64_C(" + std::to_string(value) + ")";
}

std::string integer_literal(const llvm::ConstantInt& constant)
{
    const unsigned bits = width(constant.getType());
    if (bits == 1u)
    {
        return constant.isZero() ? "false" : "true";
    }
    if (bits == 128u)
    {
        const auto& value = constant.getValue();
        const auto high = value.lshr(64u).trunc(64u).getZExtValue();
        const auto low = value.trunc(64u).getZExtValue();
        return "(((llvm_to_c_u128)" + literal(high) + " << 64u) | " + literal(low) + ")";
    }
    return literal(constant.getZExtValue());
}

std::string sign_bit(unsigned bits)
{
    if (bits == 128u)
    {
        return "((llvm_to_c_u128)1u << 127u)";
    }
    return literal(uint64_t{1} << (bits - 1u));
}

std::string narrow(const llvm::Type* type, const std::string& value)
{
    if (is_pointer(type))
    {
        return "(void *)(" + value + ")";
    }
    if (type->isFloatTy())
    {
        return "(uint32_t)(" + value + ")";
    }
    const unsigned bits = width(type);
    if (bits == 1u)
    {
        return "(((" + value + ") & UINT64_C(1)) != 0u)";
    }
    if (bits == 4u)
    {
        return "(uint8_t)((" + value + ") & UINT64_C(15))";
    }
    return "(" + c_type(type) + ")(" + value + ")";
}

std::string wide(const std::string& value, unsigned bits = 64u)
{
    return std::string("((") + (bits == 128u ? "llvm_to_c_u128" : "uint64_t") +
           ")(" + value + "))";
}

std::string symbol(const llvm::Function& function)
{
    // Preserve public ABI names. Reject identifiers that cannot be
    // represented as ordinary C symbols rather than silently renaming them.
    const std::string name = function.getName().str();
    const auto alpha = [](char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    static const std::set<std::string> reserved = {
        "auto", "break", "case", "char", "const", "continue", "default",
        "do", "double", "else", "enum", "extern", "float", "for", "goto",
        "if", "inline", "int", "long", "register", "restrict", "return",
        "short", "signed", "sizeof", "static", "struct", "switch",
        "typedef", "union", "unsigned", "void", "volatile", "while",
        "uint8_t", "uint16_t", "uint32_t", "uint64_t", "UINT64_C",
        "llvm_to_c_ashr", "memcpy", "memset", "uintptr_t", "UINT64_MAX", "UINTPTR_MAX",
        "size_t", "NULL", "CHAR_BIT", "offsetof", "LLVM_TO_C_EXPORT", "LLVM_TO_C_HIDDEN",
        "bool", "true", "false", "alignas", "alignof", "static_assert",
        "constexpr", "nullptr", "typeof", "typeof_unqual", "thread_local"
    };
    if (name.empty() || !alpha(name.front()) || reserved.contains(name) ||
        name.starts_with("llvm_to_c_"))
    {
        reject("unsupported C symbol: " + name);
    }
    for (char c : name)
    {
        if (!alpha(c) && !(c >= '0' && c <= '9') && c != '_')
        {
            reject("unsupported C symbol: " + name);
        }
    }
    return name;
}

bool supported_overflow_intrinsic(const llvm::Function* function)
{
    if (function == nullptr)
    {
        return false;
    }
    const auto id = function->getIntrinsicID();
    return id == llvm::Intrinsic::sadd_with_overflow ||
           id == llvm::Intrinsic::ssub_with_overflow;
}

bool supported_integer_intrinsic(const llvm::Function* function)
{
    return function != nullptr &&
           (function->getIntrinsicID() == llvm::Intrinsic::ctlz ||
            function->getIntrinsicID() == llvm::Intrinsic::vector_reduce_or) &&
           function->getReturnType()->isIntegerTy();
}

bool supported_vector_intrinsic(const llvm::Function* function)
{
    if (function == nullptr || !function->getReturnType()->isVectorTy())
    {
        return false;
    }
    switch (function->getIntrinsicID())
    {
    case llvm::Intrinsic::smax:
    case llvm::Intrinsic::smin:
    case llvm::Intrinsic::umax:
    case llvm::Intrinsic::umin:
    case llvm::Intrinsic::sadd_sat:
    case llvm::Intrinsic::ssub_sat:
    case llvm::Intrinsic::uadd_sat:
    case llvm::Intrinsic::usub_sat:
    case llvm::Intrinsic::abs:
    case llvm::Intrinsic::ctlz:
        return true;
    default:
        return false;
    }
}

bool supported_intrinsic(const llvm::Function* function)
{
    return supported_overflow_intrinsic(function) || supported_integer_intrinsic(function) ||
           supported_vector_intrinsic(function);
}

bool overflow_call(const llvm::Instruction& inst)
{
    const auto* call = llvm::dyn_cast<llvm::CallInst>(&inst);
    return call != nullptr && supported_overflow_intrinsic(call->getCalledFunction());
}

class c_global_emitter
{
public:
    explicit c_global_emitter(const llvm::Module& module)
        : m_module(module)
    {
        unsigned index = 0u;
        for (const auto& global : module.globals())
        {
            m_names.emplace(&global, "llvm_to_c_global_" + std::to_string(index++));
        }
    }

    std::string address(const llvm::GlobalVariable& global) const
    {
        return "((void *)&" + m_names.at(&global) + ")";
    }

    void emit(std::ostringstream& out)
    {
        // Declare every private constant before emitting any initializer,
        // including references to later globals.
        for (const auto& global : m_module.globals())
        {
            if (!global.hasLocalLinkage() || !global.isConstant() ||
                !global.hasInitializer() || global.isThreadLocal() ||
                global.isExternallyInitialized() || global.hasSection() ||
                global.getAddressSpace() != 0u ||
                global.getDLLStorageClass() != llvm::GlobalValue::DefaultStorageClass)
            {
                reject("unsupported global: " + global.getName().str());
            }
            (void)type_name(global.getValueType(), out);
        }
        for (const auto& global : m_module.globals())
        {
            const auto type = type_name(global.getValueType(), out);
            const auto alignment = global.getAlign();
            if (alignment && alignment->value() > 64u)
            {
                reject("unsupported global alignment");
            }
            // Never request an alignment smaller than the C type's natural
            // alignment. A stronger alignment is safe for private storage.
            if (alignment)
            {
                out << "alignas((" << alignment->value() << " > alignof("
                    << type << ")) ? " << alignment->value() << " : alignof("
                    << type << ")) ";
            }
            out << "static " << type << " const " << m_names.at(&global) << ";\n";
        }
        for (const auto& global : m_module.globals())
        {
            const auto type = type_name(global.getValueType(), out);
            const auto alignment = global.getAlign();
            if (alignment)
            {
                out << "alignas((" << alignment->value() << " > alignof("
                    << type << ")) ? " << alignment->value() << " : alignof("
                    << type << ")) ";
            }
            out << "static " << type << " const " << m_names.at(&global)
                << " = " << initializer(global.getInitializer()) << ";\n";
        }
        out << "\n";
    }

private:
    std::string type_name(llvm::Type* type, std::ostringstream& out)
    {
        if (type->isIntegerTy() || type->isPointerTy())
        {
            (void)storage_size(type, m_module.getDataLayout());
            return c_type(type);
        }
        if (const auto it = m_types.find(type); it != m_types.end())
        {
            return it->second;
        }

        // By-value LLVM aggregates are acyclic. Opaque pointers are leaves.
        const auto& layout = m_module.getDataLayout();
        if (!type->isSized())
        {
            reject("unsized global type");
        }
        std::string name;
        if (auto* array = llvm::dyn_cast<llvm::ArrayType>(type))
        {
            if (array->getNumElements() == 0u || array->getNumElements() > 1048576u)
            {
                reject("unsupported global array length");
            }
            const auto element = type_name(array->getElementType(), out);
            name = "llvm_to_c_type_" + std::to_string(m_types.size());
            out << "typedef " << element << " " << name << "["
                << array->getNumElements() << "];\n";
        }
        else if (auto* structure = llvm::dyn_cast<llvm::StructType>(type))
        {
            if (structure->isPacked() || structure->isOpaque() ||
                structure->getNumElements() == 0u)
            {
                reject("unsupported packed, opaque or empty global structure");
            }
            std::string fields;
            for (unsigned i = 0u; i < structure->getNumElements(); ++i)
            {
                fields += "    " + type_name(structure->getElementType(i), out) +
                          " field_" + std::to_string(i) + ";\n";
            }
            name = "llvm_to_c_type_" + std::to_string(m_types.size());
            out << "typedef struct\n{\n" << fields << "} " << name << ";\n";
            const auto* offsets = layout.getStructLayout(structure);
            for (unsigned i = 0u; i < structure->getNumElements(); ++i)
            {
                out << "static_assert(offsetof(" << name << ", field_" << i
                    << ") == " << offsets->getElementOffset(i).getFixedValue()
                    << ", \"LLVM structure offset mismatch\");\n";
            }
        }
        else
        {
            reject("unsupported global aggregate type");
        }
        out << "static_assert(sizeof(" << name << ") == "
            << layout.getTypeAllocSize(type).getFixedValue()
            << ", \"LLVM aggregate size mismatch\");\n";
        m_types.emplace(type, name);
        return name;
    }

    std::string initializer(const llvm::Constant* constant) const
    {
        const auto* type = constant->getType();
        if (const auto* integer = llvm::dyn_cast<llvm::ConstantInt>(constant))
        {
            return narrow(type, integer_literal(*integer));
        }
        if (llvm::isa<llvm::ConstantPointerNull>(constant))
        {
            return "((void *)nullptr)";
        }
        if (const auto* global = llvm::dyn_cast<llvm::GlobalVariable>(constant))
        {
            return address(*global);
        }
        if (const auto* function = llvm::dyn_cast<llvm::Function>(constant))
        {
            if (function->isIntrinsic())
            {
                reject("intrinsic address is unsupported");
            }
            return "((void *)&" + symbol(*function) + ")";
        }
        uint64_t count = 0u;
        if (const auto* array = llvm::dyn_cast<llvm::ArrayType>(type))
        {
            count = array->getNumElements();
        }
        else if (const auto* structure = llvm::dyn_cast<llvm::StructType>(type))
        {
            count = structure->getNumElements();
        }
        else
        {
            reject("unsupported global initializer");
        }
        std::string result = "{";
        for (uint64_t i = 0u; i < count; ++i)
        {
            const auto* element = constant->getAggregateElement(static_cast<unsigned>(i));
            if (element == nullptr)
            {
                reject("unsupported aggregate initializer element");
            }
            result += (i == 0u ? "" : ", ") + initializer(element);
        }
        return result + "}";
    }

    const llvm::Module& m_module;
    std::map<const llvm::GlobalVariable*, std::string> m_names;
    std::map<const llvm::Type*, std::string> m_types;
};

// SSA aggregates are values, not C views of LLVM memory. In particular,
// a wrapped array is assignable and can participate in parallel PHI copies.
class c_ssa_types
{
public:
    void declare(const llvm::Type* type, std::ostringstream& out)
    {
        if ((!type->isAggregateType() && !type->isVectorTy()) || m_names.contains(type))
        {
            return;
        }
        std::string fields;
        if (type->isVectorTy())
        {
            const auto* vector = vector_type(type);
            fields = "    " + name(vector->getElementType()) + " elements[" +
                     std::to_string(vector->getNumElements()) + "];\n";
        }
        else if (const auto* structure = llvm::dyn_cast<llvm::StructType>(type))
        {
            if (structure->isOpaque() || structure->isPacked() ||
                structure->getNumElements() == 0u)
            {
                reject("unsupported SSA structure");
            }
            for (unsigned i = 0u; i < structure->getNumElements(); ++i)
            {
                const auto* element = structure->getElementType(i);
                declare(element, out);
                fields += "    " + name(element) + " field_" + std::to_string(i) + ";\n";
            }
        }
        else
        {
            const auto* array = llvm::cast<llvm::ArrayType>(type);
            if (array->getNumElements() == 0u || array->getNumElements() > 1048576u)
            {
                reject("unsupported SSA array length");
            }
            const auto* element = array->getElementType();
            declare(element, out);
            fields = "    " + name(element) + " elements[" +
                     std::to_string(array->getNumElements()) + "];\n";
        }
        const auto alias = "llvm_to_c_ssa_" + std::to_string(m_names.size());
        out << "typedef struct\n{\n" << fields << "} " << alias << ";\n";
        if (type->isVectorTy())
        {
            const auto* vector = vector_type(type);
            const auto bits = vector->getElementType()->isFloatTy() ? 32u : width(vector->getElementType());
            // i1 masks use one C bool per lane, never LLVM packed storage.
            const auto bytes = vector->getNumElements() * (bits == 1u ? 1u : bits / 8u);
            out << "static_assert(sizeof(" << alias << ") == " << bytes
                << ", \"LLVM vector representation size mismatch\");\n";
        }
        m_names.emplace(type, alias);
    }

    std::string name(const llvm::Type* type) const
    {
        if (!type->isAggregateType() && !type->isVectorTy())
        {
            return c_type(type);
        }
        return m_names.at(type);
    }

    std::string convert(const llvm::Type* type, const std::string& expression) const
    {
        return (type->isAggregateType() || type->isVectorTy()) ?
            "(" + expression + ")" : narrow(type, expression);
    }

    static std::string member(const llvm::Type* type, llvm::ArrayRef<unsigned> indices)
    {
        std::string result;
        for (const auto index : indices)
        {
            if (const auto* structure = llvm::dyn_cast<llvm::StructType>(type))
            {
                result += ".field_" + std::to_string(index);
                type = structure->getElementType(index);
            }
            else
            {
                const auto* array = llvm::cast<llvm::ArrayType>(type);
                result += ".elements[" + std::to_string(index) + "]";
                type = array->getElementType();
            }
        }
        return result;
    }

private:
    std::map<const llvm::Type*, std::string> m_names;
};

bool supported_abi_attributes(llvm::AttributeSet attrs, const llvm::Type* type)
{
    // On the supported x64 ABI, C unsigned narrow arguments use zero
    // extension. Preserve that contract, but reject other ABI attributes.
    return !attrs.hasAttributes() ||
        (type->isIntegerTy() && width(type) < 32u &&
         attrs.getNumAttributes() == 1u && attrs.hasAttribute(llvm::Attribute::ZExt));
}

class c_function_emitter
{
public:
    c_function_emitter(const llvm::Function& function, std::ostringstream& out,
                       const c_global_emitter& globals, const c_ssa_types& types)
        : m_function(function), m_out(out), m_globals(globals), m_types(types)
    {
        unsigned next = 0u;
        for (const auto& arg : function.args())
        {
            m_values.emplace(&arg, "llvm_to_c_v" + std::to_string(next++));
        }
        unsigned block_id = 0u;
        for (const auto& block : function)
        {
            m_blocks.emplace(&block, "bb" + std::to_string(block_id++));
            for (const auto& inst : block)
            {
                if (!inst.getType()->isVoidTy())
                {
                    m_values.emplace(&inst, "llvm_to_c_v" + std::to_string(next++));
                }
            }
        }
    }

    void signature()
    {
        if (m_function.isIntrinsic() || m_function.isVarArg() ||
            m_function.getCallingConv() != llvm::CallingConv::C ||
            (!m_function.hasExternalLinkage() && !m_function.hasLocalLinkage()) ||
            m_function.hasPersonalityFn() || m_function.hasSection() ||
            (m_function.getDLLStorageClass() != llvm::GlobalValue::DefaultStorageClass &&
             (!m_function.hasDLLExportStorageClass() || m_function.hasLocalLinkage() ||
              m_function.isDeclaration())) ||
            (m_function.getVisibility() != llvm::GlobalValue::DefaultVisibility &&
             (m_function.getVisibility() != llvm::GlobalValue::HiddenVisibility ||
              !m_function.hasExternalLinkage() ||
              m_function.getDLLStorageClass() != llvm::GlobalValue::DefaultStorageClass)) ||
            !supported_abi_attributes(m_function.getAttributes().getRetAttrs(), m_function.getReturnType()))
        {
            reject("unsupported function ABI or intrinsic declaration");
        }
        // Direct C calls use the low bits of narrow integer arguments and
        // returns on the supported x64 ABI. Keep unvalidated public i1 definitions/declarations unsupported;
        // indirect boolean calls have a separate boundary contract.
        const auto abi_type = [&](const llvm::Type* type)
        {
            if (type->isFloatingPointTy())
            {
                reject("floating-point function ABI is unsupported");
            }
            if (type->isAggregateType() || type->isVectorTy())
            {
                // Both caller and callee must be generated in this TU.
                // Never expose the value representation as a host ABI.
                if (!m_function.hasLocalLinkage() || m_function.isDeclaration() ||
                    m_function.hasAddressTaken())
                {
                    reject("external or address-taken aggregate/vector ABI is unsupported");
                }
                return m_types.name(type);
            }
            if (!type->isVoidTy() && !m_function.hasLocalLinkage() &&
                !is_pointer(type) && (width(type) == 1u || width(type) == 4u))
            {
                reject("public i1/i4 ABI is not supported");
            }
            if (type->isIntegerTy(128))
            {
                reject("by-value i128 function ABI is unsupported");
            }
            return c_type(type);
        };
        if (m_function.hasDLLExportStorageClass())
        {
            m_out << "LLVM_TO_C_EXPORT ";
        }
        else if (m_function.getVisibility() == llvm::GlobalValue::HiddenVisibility)
        {
            m_out << "LLVM_TO_C_HIDDEN ";
        }
        m_out << (m_function.hasLocalLinkage() ? "static " : "")
              << abi_type(m_function.getReturnType()) << " "
              << symbol(m_function) << "(";
        bool first = true;
        for (const auto& arg : m_function.args())
        {
            if (!supported_abi_attributes(m_function.getAttributes().getParamAttrs(arg.getArgNo()), arg.getType()))
            {
                reject("unsupported parameter attributes");
            }
            m_out << (first ? "" : ", ") << abi_type(arg.getType())
                  << " " << value(&arg);
            first = false;
        }
        m_out << (first ? "void" : "") << ")";
    }

    void prototype()
    {
        signature();
        m_out << ";\n";
    }

    void emit()
    {
        signature();
        m_out << "\n{\n";
        for (const auto& block : m_function)
        {
            for (const auto& inst : block)
            {
                if (overflow_call(inst))
                {
                    // The only aggregate supported here is an intrinsic
                    // result consumed by extractvalue. No aggregate ABI.
                    const auto* call = llvm::cast<llvm::CallInst>(&inst);
                    const auto* type = call->getArgOperand(0)->getType();
                    (void)width(type);
                    for (const auto* user : inst.users())
                    {
                        if (!llvm::isa<llvm::ExtractValueInst>(user))
                        {
                            reject("overflow result must be consumed by extractvalue");
                        }
                    }
                    m_out << "    " << c_type(type) << " " << value(&inst) << "_result;\n"
                          << "    bool " << value(&inst) << "_overflow;\n";
                    continue;
                }
                if (!inst.getType()->isVoidTy())
                {
                    m_out << "    " << m_types.name(inst.getType()) << " "
                          << value(&inst) << ";\n";
                    if (const auto* alloc = llvm::dyn_cast<llvm::AllocaInst>(&inst))
                    {
                        const auto* count = llvm::dyn_cast<llvm::ConstantInt>(alloc->getArraySize());
                        if (alloc->getParent() != &m_function.getEntryBlock() ||
                            count == nullptr || count->getValue().getActiveBits() > 20u ||
                            alloc->getAddressSpace() != 0u || alloc->isUsedWithInAlloca() ||
                            alloc->isSwiftError())
                        {
                            reject("only fixed-size entry-block allocas are supported");
                        }
                        const auto size = gep_stride(alloc->getAllocatedType(),
                            m_function.getParent()->getDataLayout());
                        const uint64_t bytes = size * count->getZExtValue();
                        if (bytes == 0u || bytes > 1048576u || alloc->getAlign().value() > 64u)
                        {
                            reject("unsupported alloca size or alignment");
                        }
                        m_out << "    alignas(" << alloc->getAlign().value()
                              << ") unsigned char " << value(alloc) << "_storage["
                              << bytes << "];\n";
                    }
                    if (llvm::isa<llvm::PHINode>(inst))
                    {
                        m_out << "    " << m_types.name(inst.getType()) << " "
                              << value(&inst) << "_edge;\n";
                    }
                }
            }
        }
        // Explicit edges preserve arbitrary CFGs, including irreducible loops.
        m_out << "    goto " << m_blocks.at(&m_function.getEntryBlock()) << ";\n";
        for (const auto& block : m_function)
        {
            m_out << m_blocks.at(&block) << ":\n";
            for (const auto& inst : block)
            {
                emit_instruction(inst);
            }
        }
        m_out << "}\n\n";
    }

private:
    std::string value(const llvm::Value* operand) const
    {
        if (const auto* constant = llvm::dyn_cast<llvm::ConstantInt>(operand))
        {
            return integer_literal(*constant);
        }
        if (const auto* constant = llvm::dyn_cast<llvm::ConstantFP>(operand))
        {
            if (!constant->getType()->isFloatTy())
            {
                reject("unsupported floating-point constant");
            }
            return literal(constant->getValueAPF().bitcastToAPInt().getZExtValue());
        }
        if (llvm::isa<llvm::ConstantPointerNull>(operand))
        {
            (void)is_pointer(operand->getType());
            return "((void *)nullptr)";
        }
        if (const auto* global = llvm::dyn_cast<llvm::GlobalVariable>(operand))
        {
            return m_globals.address(*global);
        }
        if (const auto* function = llvm::dyn_cast<llvm::Function>(operand))
        {
            if (function->isIntrinsic())
            {
                reject("intrinsic address is unsupported");
            }
            return "((void *)&" + symbol(*function) + ")";
        }
        if (const auto* constant = llvm::dyn_cast<llvm::Constant>(operand);
            constant != nullptr && (constant->getType()->isAggregateType() ||
                                    constant->getType()->isVectorTy()))
        {
            if (llvm::isa<llvm::UndefValue>(constant) || llvm::isa<llvm::PoisonValue>(constant))
            {
                reject("unsupported aggregate undef or poison operand");
            }
            const auto* type = constant->getType();
            const auto* array = llvm::dyn_cast<llvm::ArrayType>(type);
            const auto* vector = type->isVectorTy() ? vector_type(type) : nullptr;
            const auto count = vector != nullptr ? vector->getNumElements() :
                array != nullptr ? array->getNumElements() :
                llvm::cast<llvm::StructType>(type)->getNumElements();
            const bool wrapped = array != nullptr || vector != nullptr;
            std::string result = "((" + m_types.name(type) + "){" +
                                 (wrapped ? "{" : "");
            for (uint64_t i = 0u; i < count; ++i)
            {
                const auto* element = constant->getAggregateElement(static_cast<unsigned>(i));
                if (element == nullptr)
                {
                    reject("unsupported aggregate constant element");
                }
                const bool unspecified_lane = vector != nullptr &&
                    (llvm::isa<llvm::UndefValue>(element) || llvm::isa<llvm::PoisonValue>(element));
                result += (i == 0u ? "" : ", ") +
                          (unspecified_lane ? "0" : value(element));
            }
            return result + (wrapped ? "}})" : "})");
        }
        const auto it = m_values.find(operand);
        if (it == m_values.end())
        {
            reject("unsupported operand (including undef, poison or constant expression)");
        }
        return it->second;
    }

    void edge(const llvm::BasicBlock* from, const llvm::BasicBlock* to)
    {
        // PHIs are parallel edge assignments, not sequential SSA copies.
        for (const auto& inst : *to)
        {
            const auto* phi = llvm::dyn_cast<llvm::PHINode>(&inst);
            if (phi == nullptr)
            {
                break;
            }
            m_out << "    " << value(phi) << "_edge = "
                  << value(phi->getIncomingValueForBlock(from)) << ";\n";
        }
        for (const auto& inst : *to)
        {
            if (!llvm::isa<llvm::PHINode>(inst))
            {
                break;
            }
            m_out << "    " << value(&inst) << " = "
                  << value(&inst) << "_edge;\n";
        }
        m_out << "    goto " << m_blocks.at(to) << ";\n";
    }

    void assign(const llvm::Instruction& inst, const std::string& expression)
    {
        m_out << "    " << value(&inst) << " = "
              << m_types.convert(inst.getType(), expression) << ";\n";
    }

    void emit_call(const llvm::Instruction& inst, const llvm::CallInst* call)
    {
        if (overflow_call(inst))
        {
            if (call->hasOperandBundles() || call->isMustTailCall() ||
                call->getCallingConv() != llvm::CallingConv::C)
            {
                reject("unsupported overflow intrinsic call");
            }
            const auto* type = call->getArgOperand(0)->getType();
            const auto bits = width(type);
            const auto sign = sign_bit(bits);
            const auto a = wide(value(call->getArgOperand(0)), bits);
            const auto b = wide(value(call->getArgOperand(1)), bits);
            const bool add = call->getCalledFunction()->getIntrinsicID() ==
                             llvm::Intrinsic::sadd_with_overflow;
            const auto result = value(call) + "_result";
            // Perform modulo arithmetic in unsigned C, then test
            // the sign-bit identities for signed add/sub overflow.
            m_out << "    " << result << " = "
                  << narrow(type, a + (add ? " + " : " - ") + b) << ";\n";
            m_out << "    " << value(call) << "_overflow = ((("
                  << (add ? "~" : "") << "(" << a << " ^ " << b << ") & ("
                  << a << " ^ " << wide(result, bits) << ")) & " << sign << ") != 0u);\n";
            return;
        }
        if (supported_vector_intrinsic(call->getCalledFunction()))
        {
            const auto* vector = vector_type(call->getType());
            if (call->hasOperandBundles() || call->isMustTailCall() ||
                call->getCallingConv() != llvm::CallingConv::C ||
                call->arg_size() != 2u)
            {
                reject("unsupported vector intrinsic call");
            }
            const auto id = call->getCalledFunction()->getIntrinsicID();
            if (id == llvm::Intrinsic::abs || id == llvm::Intrinsic::ctlz)
            {
                const auto bits = width(vector->getElementType());
                if (!llvm::isa<llvm::ConstantInt>(call->getArgOperand(1)))
                {
                    reject("unsupported vector intrinsic flag");
                }
                const auto lane = wide("(" + value(call->getArgOperand(0)) +
                                       ").elements[llvm_to_c_lane]");
                const auto expression = id == llvm::Intrinsic::ctlz ?
                    "llvm_to_c_ctlz(" + lane + ", " + std::to_string(bits) + "u)" :
                    "(" + lane + " & " + sign_bit(bits) + ") != 0u ? UINT64_C(0) - " + lane + " : " + lane;
                m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                      << vector->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                      << value(&inst) << ".elements[llvm_to_c_lane] = "
                      << narrow(vector->getElementType(), expression) << ";\n    }\n";
                return;
            }
            const bool signed_compare = id == llvm::Intrinsic::smax || id == llvm::Intrinsic::smin;
            const bool maximum = id == llvm::Intrinsic::smax || id == llvm::Intrinsic::umax;
            const unsigned bits = width(vector->getElementType());
            const auto lhs = "(" + value(call->getArgOperand(0)) + ").elements[llvm_to_c_lane]";
            const auto rhs = "(" + value(call->getArgOperand(1)) + ").elements[llvm_to_c_lane]";
            const auto key = [&](const std::string& operand)
            {
                return signed_compare ? "(" + wide(operand) + " ^ " + sign_bit(bits) + ")" :
                    wide(operand);
            };
            const bool saturating = id == llvm::Intrinsic::sadd_sat || id == llvm::Intrinsic::ssub_sat ||
                id == llvm::Intrinsic::uadd_sat || id == llvm::Intrinsic::usub_sat;
            const bool subtract = id == llvm::Intrinsic::ssub_sat || id == llvm::Intrinsic::usub_sat;
            const bool signed_sat = id == llvm::Intrinsic::sadd_sat || id == llvm::Intrinsic::ssub_sat;
            const auto expression = saturating ?
                "llvm_to_c_saturate(" + wide(lhs) + ", " + wide(rhs) + ", " +
                std::to_string(bits) + "u, " + (subtract ? "true" : "false") + ", " +
                (signed_sat ? "true" : "false") + ")" :
                key(lhs) + (maximum ? " > " : " < ") + key(rhs) + " ? " + lhs + " : " + rhs;
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << vector->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << narrow(vector->getElementType(), expression) << ";\n    }\n";
            return;
        }
        if (supported_integer_intrinsic(call->getCalledFunction()))
        {
            if (call->getCalledFunction()->getIntrinsicID() == llvm::Intrinsic::vector_reduce_or)
            {
                if (call->hasOperandBundles() || call->isMustTailCall() ||
                    call->getCallingConv() != llvm::CallingConv::C || call->arg_size() != 1u)
                {
                    reject("unsupported vector reduction call");
                }
                const auto* vector = vector_type(call->getArgOperand(0)->getType());
                std::string expression = "UINT64_C(0)";
                for (unsigned lane = 0u; lane < vector->getNumElements(); ++lane)
                {
                    expression += " | (" + value(call->getArgOperand(0)) +
                        ").elements[" + std::to_string(lane) + "]";
                }
                assign(inst, expression);
                return;
            }
            const auto* type = call->getType();
            if (call->hasOperandBundles() || call->isMustTailCall() ||
                call->getCallingConv() != llvm::CallingConv::C ||
                call->arg_size() != 2u || call->getArgOperand(0)->getType() != type ||
                !llvm::isa<llvm::ConstantInt>(call->getArgOperand(1)))
            {
                reject("unsupported ctlz intrinsic call");
            }
            const auto bits = width(type);
            // The second operand is the zero-is-poison flag. Returning the
            // width for zero is exact when false and a refinement when
            // true; no C undefined behaviour is introduced on that input.
            assign(inst, "llvm_to_c_ctlz(" + wide(value(call->getArgOperand(0)), bits) +
                         ", " + std::to_string(bits) + "u)");
            return;
        }
        const auto* type = call->getFunctionType();
        if (type->isVarArg() || call->getCallingConv() != llvm::CallingConv::C ||
            call->isMustTailCall() || call->hasOperandBundles() ||
            !supported_abi_attributes(call->getAttributes().getRetAttrs(), call->getType()))
        {
            reject("unsupported call ABI");
        }
        const auto* callee = call->getCalledFunction();
        std::string expression;
        if (callee != nullptr)
        {
            if (callee->isIntrinsic() || callee->getFunctionType() != type)
            {
                reject("unsupported intrinsic or mismatched call signature");
            }
            expression = symbol(*callee);
        }
        else
        {
            if (!is_pointer(call->getCalledOperand()->getType()))
            {
                reject("unsupported indirect callee");
            }
            // This is the host C callback ABI, not a guest address.
            // Only conventional flat hosts with compatible object/function
            // pointer representations are supported.
            const auto callback_type = [](const llvm::Type* t)
            {
                if (t->isFloatingPointTy())
                {
                    reject("floating-point callback ABI is unsupported");
                }
                if (t->isIntegerTy(4))
                {
                    reject("i4 callback ABI is unsupported");
                }
                if (t->isIntegerTy(128))
                {
                    reject("by-value i128 callback ABI is unsupported");
                }
                return c_type(t);
            };
            expression = "((" + callback_type(type->getReturnType()) + " (*)(";
            bool first = true;
            for (const auto* param : type->params())
            {
                expression += (first ? "" : ", ") + callback_type(param);
                first = false;
            }
            expression += first ? "void))" : "))";
            expression += value(call->getCalledOperand()) + ")";
        }
        expression += "(";
        for (unsigned i = 0u; i < call->arg_size(); ++i)
        {
            const auto* arg = call->getArgOperand(i);
            const auto attrs = call->getAttributes().getParamAttrs(i);
            if (!supported_abi_attributes(attrs, arg->getType()))
            {
                reject("unsupported call parameter attributes");
            }
            // A bare LLVM i1 argument may leave upper bits of its
            // ABI byte unspecified. A C bool callee requires a
            // canonical byte. Require the explicit boundary contract.
            if (callee == nullptr && arg->getType()->isIntegerTy(1) &&
                !attrs.hasAttribute(llvm::Attribute::ZExt))
            {
                reject("indirect bool argument requires zeroext");
            }
            if (i != 0u)
            {
                expression += ", ";
            }
            expression += m_types.convert(arg->getType(), value(arg));
        }
        expression += ")";
        if (inst.getType()->isVoidTy())
        {
            m_out << "    " << expression << ";\n";
        }
        else
        {
            assign(inst, expression);
        }
        return;
    }

    void emit_load(const llvm::LoadInst* load, const llvm::DataLayout& layout)
    {
        if (load->isAtomic() || load->isVolatile())
        {
            reject("atomic or volatile load is unsupported");
        }
        (void)is_pointer(load->getPointerOperand()->getType());
        (void)storage_size(load->getType(), layout);
        if (load->getType()->isIntegerTy(1))
        {
            // LLVM i1 occupies one byte in memory. Do not copy a
            // noncanonical byte directly into a C bool object.
            m_out << "    {\n        uint8_t loaded_bits;\n"
                  << "        memcpy(&loaded_bits, " << value(load->getPointerOperand())
                  << ", 1u);\n        " << value(load)
                  << " = (loaded_bits & 1u) != 0u;\n    }\n";
            return;
        }
        m_out << "    memcpy(&" << value(load) << ", "
              << value(load->getPointerOperand()) << ", sizeof("
              << value(load) << "));\n";
        return;
    }

    void emit_store(const llvm::StoreInst* store, const llvm::DataLayout& layout)
    {
        if (store->isAtomic() || store->isVolatile())
        {
            reject("atomic or volatile store is unsupported");
        }
        const auto* stored = store->getValueOperand();
        (void)is_pointer(store->getPointerOperand()->getType());
        if (stored->getType()->isArrayTy() &&
            llvm::isa<llvm::ConstantAggregateZero>(stored))
        {
            // LLVM integer arrays have a byte-exact zero representation.
            // Do not extend this to pointers, structs, arbitrary SSA
            // aggregates or padded/sub-byte integer element layouts.
            auto* element = stored->getType();
            while (auto* array = llvm::dyn_cast<llvm::ArrayType>(element))
            {
                element = array->getElementType();
            }
            if (!element->isIntegerTy() || width(element) < 8u)
            {
                reject("unsupported zero array element type");
            }
            (void)storage_size(element, layout);
            const auto size = gep_stride(stored->getType(), layout);
            if (size == 0u || size > 1048576u)
            {
                reject("unsupported zero array store size");
            }
            m_out << "    memset(" << value(store->getPointerOperand())
                  << ", 0, " << size << "u);\n";
            return;
        }
        (void)storage_size(stored->getType(), layout);
        if (stored->getType()->isIntegerTy(1))
        {
            m_out << "    {\n        const uint8_t stored_bits = "
                  << m_types.convert(stored->getType(), value(stored))
                  << " ? 1u : 0u;\n        memcpy("
                  << value(store->getPointerOperand())
                  << ", &stored_bits, 1u);\n    }\n";
            return;
        }
        // A typed temporary also handles constants; memcpy avoids C
        // aliasing and alignment assumptions for arbitrary LLVM storage.
        m_out << "    {\n        " << m_types.name(stored->getType())
              << " stored_value = " << m_types.convert(stored->getType(), value(stored))
              << ";\n        memcpy(" << value(store->getPointerOperand())
              << ", &stored_value, sizeof(stored_value));\n    }\n";
        return;
    }

    void emit_gep(const llvm::Instruction& inst, const llvm::GetElementPtrInst* gep, const llvm::DataLayout& layout)
    {
        if (!is_pointer(gep->getType()))
        {
            reject("unsupported GEP result");
        }
        auto* current = gep->getSourceElementType();
        std::string expression = "(uintptr_t)" + value(gep->getPointerOperand());
        (void)gep_stride(current, layout);
        bool first = true;
        for (const auto& use : gep->indices())
        {
            const auto* index = use.get();
            if (!first)
            {
                if (auto* structure = llvm::dyn_cast<llvm::StructType>(current))
                {
                    const auto* field = llvm::dyn_cast<llvm::ConstantInt>(index);
                    if (field == nullptr || field->getZExtValue() >= structure->getNumElements())
                    {
                        reject("invalid GEP structure field");
                    }
                    const auto member = static_cast<unsigned>(field->getZExtValue());
                    const auto offset = layout.getStructLayout(structure)->getElementOffset(member);
                    expression += " + (uintptr_t)" + literal(offset.getFixedValue());
                    current = structure->getElementType(member);
                    continue;
                }
                if (auto* array = llvm::dyn_cast<llvm::ArrayType>(current))
                {
                    current = array->getElementType();
                }
                else if (current->isVectorTy())
                {
                    current = vector_type(current)->getElementType();
                }
                else
                {
                    reject("unsupported nested GEP type");
                }
            }
            first = false;
            const auto scale = gep_stride(current, layout);
            const auto index_bits = width(index->getType());
            // The DataLayout index width is 64; wider indices truncate.
            const auto sign = sign_bit(index_bits > 64u ? 64u : index_bits);
            const auto offset = "((" + wide(value(index)) + " ^ " + sign + ") - " + sign + ")";
            expression += " + (uintptr_t)(" + offset + " * " + literal(scale) + ")";
        }
        // LLVM DataLayout owns the offsets, including aggregate padding.
        // Pointer-width arithmetic preserves negative indices.
        assign(inst, expression);
        return;
    }

    void emit_extract_element(const llvm::Instruction& inst, const llvm::ExtractElementInst* extract)
    {
        const auto* source = extract->getVectorOperand();
        const auto* vector = vector_type(source->getType());
        const auto* index = extract->getIndexOperand();
        (void)width(index->getType());
        // Out-of-range indices are poison in LLVM; avoid C out-of-bounds
        // accesses by choosing a deterministic lane on those inputs.
        assign(inst, "(" + value(source) + ").elements[(" +
                     wide(value(index), width(index->getType())) + ") % " +
                     std::to_string(vector->getNumElements()) + "u]");
        return;
    }

    void emit_insert_element(const llvm::Instruction& inst, const llvm::InsertElementInst* insert)
    {
        const auto* vector = vector_type(inst.getType());
        const auto* source = insert->getOperand(0);
        const auto* index = insert->getOperand(2);
        const auto* element = insert->getOperand(1);
        const bool seed = llvm::isa<llvm::UndefValue>(source) ||
                          llvm::isa<llvm::PoisonValue>(source);
        assign(inst, seed ? "(" + m_types.name(inst.getType()) + "){0}" : value(source));
        m_out << "    " << value(&inst) << ".elements[("
              << wide(value(index), width(index->getType())) << ") % "
              << vector->getNumElements() << "u] = "
              << narrow(element->getType(), value(element)) << ";\n";
        return;
    }

    void emit_shuffle_vector(const llvm::Instruction& inst, const llvm::ShuffleVectorInst* shuffle)
    {
        const auto* source_type = vector_type(shuffle->getOperand(0)->getType());
        const auto* result_type = vector_type(inst.getType());
        const auto count = source_type->getNumElements();
        const auto mask = shuffle->getShuffleMask();
        if (mask.size() != result_type->getNumElements())
        {
            reject("invalid shuffle mask");
        }
        for (unsigned lane = 0u; lane < mask.size(); ++lane)
        {
            const int index = mask[lane];
            std::string expression = "0";
            if (index >= 0)
            {
                const auto* source = shuffle->getOperand(static_cast<unsigned>(index) / count);
                if (!llvm::isa<llvm::UndefValue>(source) && !llvm::isa<llvm::PoisonValue>(source))
                {
                    expression = "(" + value(source) + ").elements[" +
                        std::to_string(static_cast<unsigned>(index) % count) + "]";
                }
            }
            m_out << "    " << value(&inst) << ".elements[" << lane << "] = "
                  << expression << ";\n";
        }
        return;
    }

    void emit_bitcast(const llvm::Instruction& inst, const llvm::BitCastInst* cast)
    {
        const auto* source = cast->getOperand(0);
        if ((source->getType()->isFloatTy() && inst.getType()->isIntegerTy(32)) ||
            (source->getType()->isIntegerTy(32) && inst.getType()->isFloatTy()))
        {
            // Both values have the same exact integer representation.
            assign(inst, value(source));
            return;
        }
        const auto* src_mask = llvm::dyn_cast<llvm::FixedVectorType>(source->getType());
        const auto* dst_mask = llvm::dyn_cast<llvm::FixedVectorType>(inst.getType());
        if (src_mask != nullptr && src_mask->getElementType()->isIntegerTy(1) &&
            inst.getType()->isIntegerTy(src_mask->getNumElements()))
        {
            std::string expression = "UINT64_C(0)";
            for (unsigned lane = 0u; lane < src_mask->getNumElements(); ++lane)
            {
                expression += " | ((uint64_t)(" + value(source) + ").elements[" +
                    std::to_string(lane) + "] << " + std::to_string(lane) + "u)";
            }
            assign(inst, expression);
            return;
        }
        if (dst_mask != nullptr && dst_mask->getElementType()->isIntegerTy(1) &&
            source->getType()->isIntegerTy(dst_mask->getNumElements()))
        {
            for (unsigned lane = 0u; lane < dst_mask->getNumElements(); ++lane)
            {
                m_out << "    " << value(&inst) << ".elements[" << lane
                      << "] = ((" << wide(value(source)) << " >> " << lane
                      << "u) & 1u) != 0u;\n";
            }
            return;
        }
        if ((!source->getType()->isVectorTy() && !inst.getType()->isVectorTy()) ||
            (!source->getType()->isVectorTy() && !source->getType()->isIntegerTy(128)) ||
            (!inst.getType()->isVectorTy() && !inst.getType()->isIntegerTy(128)))
        {
            reject("unsupported bitcast");
        }
        const auto& layout = m_function.getParent()->getDataLayout();
        if (storage_size(source->getType(), layout) != 16u ||
            storage_size(inst.getType(), layout) != 16u)
        {
            reject("unsupported vector bitcast layout");
        }
        m_out << "    {\n        " << m_types.name(source->getType())
              << " bitcast_source = " << m_types.convert(source->getType(), value(source))
              << ";\n        memcpy(&" << value(&inst)
              << ", &bitcast_source, 16u);\n    }\n";
        return;
    }

    void emit_int_to_float(const llvm::Instruction& inst)
    {
        using I = llvm::Instruction;
        const auto* source = inst.getOperand(0);
        if (inst.getType()->isVectorTy())
        {
            const auto* dest = vector_type(inst.getType());
            const auto* input = vector_type(source->getType());
            if (!dest->getElementType()->isFloatTy())
            {
                reject("unsupported vector floating conversion");
            }
            const auto bits = width(input->getElementType());
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << dest->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = llvm_to_c_int_to_f32("
                  << wide("(" + value(source) + ").elements[llvm_to_c_lane]", bits)
                  << ", " << bits << "u, "
                  << (inst.getOpcode() == I::SIToFP ? "true" : "false") << ");\n    }\n";
            return;
        }
        if (!inst.getType()->isFloatTy())
        {
            reject("only scalar integer to binary32 conversion is supported");
        }
        const auto bits = width(source->getType());
        assign(inst, "llvm_to_c_int_to_f32(" + wide(value(source), bits) +
                     ", " + std::to_string(bits) + "u, " +
                     (inst.getOpcode() == I::SIToFP ? "true)" : "false)"));
        return;
    }

    void emit_float_to_int(const llvm::Instruction& inst, const llvm::FPToSIInst* cast)
    {
        const auto* source = cast->getOperand(0);
        if (inst.getType()->isVectorTy())
        {
            const auto* dest = vector_type(inst.getType());
            const auto* input = vector_type(source->getType());
            if (!input->getElementType()->isFloatTy())
            {
                reject("unsupported vector fptosi");
            }
            const auto expression = "llvm_to_c_f32_to_si((" + value(source) +
                ").elements[llvm_to_c_lane], " + std::to_string(width(dest->getElementType())) + "u)";
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << dest->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << narrow(dest->getElementType(), expression) << ";\n    }\n";
            return;
        }
        if (!source->getType()->isFloatTy())
        {
            reject("only scalar binary32 fptosi is supported");
        }
        const auto bits = width(inst.getType());
        assign(inst, "llvm_to_c_f32_to_si(" + narrow(source->getType(), value(source)) +
                     ", " + std::to_string(bits) + "u)");
        return;
    }

    void emit_extract_value(const llvm::Instruction& inst, const llvm::ExtractValueInst* extract)
    {
        const auto* producer = llvm::dyn_cast<llvm::Instruction>(extract->getAggregateOperand());
        if (producer != nullptr && overflow_call(*producer))
        {
            if (extract->getNumIndices() != 1u || extract->getIndices()[0] > 1u)
            {
                reject("unsupported overflow extractvalue");
            }
            assign(inst, value(producer) +
                         (extract->getIndices()[0] == 0u ? "_result" : "_overflow"));
        }
        else
        {
            const auto* aggregate = extract->getAggregateOperand();
            assign(inst, "(" + value(aggregate) + ")" +
                         c_ssa_types::member(aggregate->getType(), extract->getIndices()));
        }
        return;
    }

    void emit_insert_value(const llvm::Instruction& inst, const llvm::InsertValueInst* insert)
    {
        const auto* aggregate = insert->getAggregateOperand();
        const auto* element = insert->getInsertedValueOperand();
        // A poison/undef seed is common in aggregate constructors.
        // Choose zero for untouched fields as a refinement on defined
        // executions. Arbitrary poison operands and freeze remain rejected.
        const bool seed = llvm::isa<llvm::UndefValue>(aggregate) ||
                          llvm::isa<llvm::PoisonValue>(aggregate);
        assign(inst, seed ? "(" + m_types.name(inst.getType()) + "){0}" : value(aggregate));
        m_out << "    " << value(&inst)
              << c_ssa_types::member(inst.getType(), insert->getIndices())
              << " = " << m_types.convert(element->getType(), value(element)) << ";\n";
        return;
    }

    void emit_compare(const llvm::Instruction& inst, const llvm::ICmpInst* cmp)
    {
        if (is_pointer(cmp->getOperand(0)->getType()))
        {
            if (!cmp->isEquality())
            {
                reject("ordered pointer comparison is unsupported");
            }
            assign(inst, "(uintptr_t)" + value(cmp->getOperand(0)) +
                (cmp->getPredicate() == llvm::CmpInst::ICMP_EQ ? " == " : " != ") +
                "(uintptr_t)" + value(cmp->getOperand(1)));
            return;
        }
        const auto* operand_type = cmp->getOperand(0)->getType();
        const auto* vector = operand_type->isVectorTy() ? vector_type(operand_type) : nullptr;
        const unsigned bits = width(vector != nullptr ? vector->getElementType() : operand_type);
        const auto lane = [&](const llvm::Value* operand)
        {
            return vector != nullptr ? "(" + value(operand) + ").elements[llvm_to_c_lane]" :
                value(operand);
        };
        std::string a = wide(lane(cmp->getOperand(0)), bits);
        std::string b = wide(lane(cmp->getOperand(1)), bits);
        if (cmp->isSigned())
        {
            const auto sign = sign_bit(bits);
            a = "(" + a + " ^ " + sign + ")";
            b = "(" + b + " ^ " + sign + ")";
        }
        const char* op = nullptr;
        switch (cmp->getPredicate())
        {
        case llvm::CmpInst::ICMP_EQ: op = "=="; break;
        case llvm::CmpInst::ICMP_NE: op = "!="; break;
        case llvm::CmpInst::ICMP_SLT: case llvm::CmpInst::ICMP_ULT: op = "<"; break;
        case llvm::CmpInst::ICMP_SLE: case llvm::CmpInst::ICMP_ULE: op = "<="; break;
        case llvm::CmpInst::ICMP_SGT: case llvm::CmpInst::ICMP_UGT: op = ">"; break;
        case llvm::CmpInst::ICMP_SGE: case llvm::CmpInst::ICMP_UGE: op = ">="; break;
        default: reject("unsupported comparison");
        }
        if (vector != nullptr)
        {
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << vector->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << a << " " << op << " " << b << ";\n    }\n";
        }
        else
        {
            assign(inst, a + " " + op + " " + b);
        }
        return;
    }

    void emit_select(const llvm::Instruction& inst, const llvm::SelectInst* select)
    {
        if (select->getCondition()->getType()->isVectorTy())
        {
            const auto* vector = vector_type(inst.getType());
            const auto lane = [&](const llvm::Value* operand)
            {
                return "(" + value(operand) + ").elements[llvm_to_c_lane]";
            };
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << vector->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << lane(select->getCondition()) << " ? " << lane(select->getTrueValue())
                  << " : " << lane(select->getFalseValue()) << ";\n    }\n";
            return;
        }
        assign(inst, value(select->getCondition()) + " ? " +
                     value(select->getTrueValue()) + " : " +
                     value(select->getFalseValue()));
        return;
    }

    void emit_integer_cast(const llvm::Instruction& inst)
    {
        using I = llvm::Instruction;
        if (inst.getType()->isVectorTy())
        {
            const auto* source = vector_type(inst.getOperand(0)->getType());
            const auto* dest = vector_type(inst.getType());
            const auto bits = width(source->getElementType());
            std::string expression = wide("(" + value(inst.getOperand(0)) +
                                          ").elements[llvm_to_c_lane]");
            if (inst.getOpcode() == I::SExt)
            {
                const auto sign = sign_bit(bits);
                expression = "(" + expression + " ^ " + sign + ") - " + sign;
            }
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << dest->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << narrow(dest->getElementType(), expression) << ";\n    }\n";
            return;
        }
        const unsigned bits = width(inst.getOperand(0)->getType());
        const auto dest_bits = width(inst.getType());
        std::string a = wide(value(inst.getOperand(0)), bits > dest_bits ? bits : dest_bits);
        if (inst.getOpcode() == I::SExt)
        {
            const auto sign = sign_bit(bits);
            a = "(" + a + " ^ " + sign + ") - " + sign;
        }
        assign(inst, a);
        return;
    }

    void emit_binary(const llvm::Instruction& inst, const llvm::BinaryOperator* binary)
    {
        using I = llvm::Instruction;
        if (binary->getType()->isVectorTy())
        {
            const auto* vector = vector_type(binary->getType());
            const auto* element = vector->getElementType();
            const unsigned bits = width(element);
            const auto a = wide("(" + value(binary->getOperand(0)) +
                                ").elements[llvm_to_c_lane]");
            const auto b = wide("(" + value(binary->getOperand(1)) +
                                ").elements[llvm_to_c_lane]");
            std::string expression;
            switch (inst.getOpcode())
            {
            case I::Add: expression = a + " + " + b; break;
            case I::Sub: expression = a + " - " + b; break;
            case I::Mul: expression = a + " * " + b; break;
            case I::And: expression = a + " & " + b; break;
            case I::Or: expression = a + " | " + b; break;
            case I::Xor: expression = a + " ^ " + b; break;
            case I::Shl: expression = a + " << (" + b + " % " + std::to_string(bits) + "u)"; break;
            case I::LShr: expression = a + " >> (" + b + " % " + std::to_string(bits) + "u)"; break;
            case I::AShr:
                expression = "llvm_to_c_ashr(" + a + ", " + b + ", " +
                             std::to_string(bits) + "u)";
                break;
            default: reject("unsupported vector binary opcode");
            }
            m_out << "    for (unsigned llvm_to_c_lane = 0u; llvm_to_c_lane < "
                  << vector->getNumElements() << "u; ++llvm_to_c_lane)\n    {\n        "
                  << value(&inst) << ".elements[llvm_to_c_lane] = "
                  << narrow(element, expression) << ";\n    }\n";
            return;
        }
        const unsigned bits = width(binary->getType());
        const auto a = wide(value(binary->getOperand(0)), bits);
        const auto b = wide(value(binary->getOperand(1)), bits);
        const char* op = nullptr;
        switch (inst.getOpcode())
        {
        case I::Add: op = "+"; break;
        case I::Sub: op = "-"; break;
        case I::Mul: op = "*"; break;
        case I::And: op = "&"; break;
        case I::Or: op = "|"; break;
        case I::Xor: op = "^"; break;
        case I::Shl: op = "<<"; break;
        case I::LShr: op = ">>"; break;
        case I::UDiv: op = "/"; break;
        case I::URem: op = "%"; break;
        case I::SDiv:
        case I::SRem:
            assign(inst, std::string(bits == 128u ? "llvm_to_c_signed_divrem128(" : "llvm_to_c_signed_divrem(") + a + ", " + b + ", " +
                         std::to_string(bits) + "u, " +
                         (inst.getOpcode() == I::SRem ? "1u)" : "0u)"));
            return;
        case I::AShr:
            assign(inst, std::string(bits == 128u ? "llvm_to_c_ashr128(" : "llvm_to_c_ashr(") + a + ", " + b + ", " +
                         std::to_string(bits) + "u)");
            return;
        default: reject(std::string("unsupported opcode: ") + inst.getOpcodeName());
        }
        // Widen before arithmetic to avoid C's signed integer promotions.
        // LLVM poison (e.g. oversized shifts or violated nowrap flags)
        // is outside this milestone's defined-behaviour contract.
        assign(inst, a + " " + op + " " + b);
        return;
    }

    void emit_instruction(const llvm::Instruction& inst)
    {
        using I = llvm::Instruction;
        if (llvm::isa<llvm::PHINode>(inst))
        {
            return;
        }
        if (const auto* ret = llvm::dyn_cast<llvm::ReturnInst>(&inst))
        {
            m_out << "    return";
            if (ret->getReturnValue() != nullptr)
            {
                m_out << " " << value(ret->getReturnValue());
            }
            m_out << ";\n";
            return;
        }
        if (const auto* branch = llvm::dyn_cast<llvm::BranchInst>(&inst))
        {
            if (branch->isUnconditional())
            {
                edge(inst.getParent(), branch->getSuccessor(0));
            }
            else
            {
                m_out << "    if (" << value(branch->getCondition()) << ")\n    {\n";
                edge(inst.getParent(), branch->getSuccessor(0));
                m_out << "    }\n    else\n    {\n";
                edge(inst.getParent(), branch->getSuccessor(1));
                m_out << "    }\n";
            }
            return;
        }
        if (const auto* sw = llvm::dyn_cast<llvm::SwitchInst>(&inst))
        {
            m_out << "    switch (" << value(sw->getCondition()) << ")\n    {\n";
            for (const auto& entry : sw->cases())
            {
                m_out << "    case " << value(entry.getCaseValue()) << ":\n";
                edge(inst.getParent(), entry.getCaseSuccessor());
            }
            m_out << "    default:\n";
            edge(inst.getParent(), sw->getDefaultDest());
            m_out << "    }\n";
            return;
        }
        if (const auto* alloc = llvm::dyn_cast<llvm::AllocaInst>(&inst))
        {
            assign(inst, value(alloc) + "_storage");
            return;
        }
        if (const auto* extract = llvm::dyn_cast<llvm::ExtractElementInst>(&inst))
        {
            emit_extract_element(inst, extract);
            return;
        }
        if (const auto* insert = llvm::dyn_cast<llvm::InsertElementInst>(&inst))
        {
            emit_insert_element(inst, insert);
            return;
        }
        if (const auto* shuffle = llvm::dyn_cast<llvm::ShuffleVectorInst>(&inst))
        {
            emit_shuffle_vector(inst, shuffle);
            return;
        }
        if (const auto* cast = llvm::dyn_cast<llvm::BitCastInst>(&inst))
        {
            emit_bitcast(inst, cast);
            return;
        }
        if (inst.getOpcode() == I::SIToFP || inst.getOpcode() == I::UIToFP)
        {
            emit_int_to_float(inst);
            return;
        }
        if (const auto* cast = llvm::dyn_cast<llvm::FPToSIInst>(&inst))
        {
            emit_float_to_int(inst, cast);
            return;
        }
        if (const auto* extract = llvm::dyn_cast<llvm::ExtractValueInst>(&inst))
        {
            emit_extract_value(inst, extract);
            return;
        }
        if (const auto* insert = llvm::dyn_cast<llvm::InsertValueInst>(&inst))
        {
            emit_insert_value(inst, insert);
            return;
        }
        if (const auto* call = llvm::dyn_cast<llvm::CallInst>(&inst))
        {
            emit_call(inst, call);
            return;
        }
        const auto& layout = m_function.getParent()->getDataLayout();
        if (const auto* load = llvm::dyn_cast<llvm::LoadInst>(&inst))
        {
            emit_load(load, layout);
            return;
        }
        if (const auto* store = llvm::dyn_cast<llvm::StoreInst>(&inst))
        {
            emit_store(store, layout);
            return;
        }
        if (const auto* gep = llvm::dyn_cast<llvm::GetElementPtrInst>(&inst))
        {
            emit_gep(inst, gep, layout);
            return;
        }
        if (const auto* cmp = llvm::dyn_cast<llvm::ICmpInst>(&inst))
        {
            emit_compare(inst, cmp);
            return;
        }
        if (const auto* select = llvm::dyn_cast<llvm::SelectInst>(&inst))
        {
            emit_select(inst, select);
            return;
        }
        if (inst.getOpcode() == I::Trunc || inst.getOpcode() == I::ZExt ||
            inst.getOpcode() == I::SExt)
        {
            emit_integer_cast(inst);
            return;
        }
        if (const auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(&inst))
        {
            emit_binary(inst, binary);
            return;
        }
        reject(std::string("unsupported opcode: ") + inst.getOpcodeName());
    }

    const llvm::Function& m_function;
    std::ostringstream& m_out;
    const c_global_emitter& m_globals;
    const c_ssa_types& m_types;
    std::map<const llvm::Value*, std::string> m_values;
    std::map<const llvm::BasicBlock*, std::string> m_blocks;
};
}

bool emit_c(const llvm::Module& module, std::string& output, std::string& error)
{
    std::string verification;
    llvm::raw_string_ostream diagnostic(verification);
    if (llvm::verifyModule(module, &diagnostic))
    {
        error = diagnostic.str();
        return false;
    }
    try
    {
        if (!module.alias_empty() ||
            !module.ifunc_empty() || !module.getModuleInlineAsm().empty())
        {
            reject("aliases, ifuncs and module assembly are unsupported");
        }
        const auto& layout = module.getDataLayout();
        if (!layout.isLittleEndian() || layout.getPointerSizeInBits(0) != 64u ||
            layout.getIndexSizeInBits(0) != 64u || layout.isNonIntegralAddressSpace(0))
        {
            reject("only little-endian integral 64-bit pointer layouts are supported");
        }
        std::ostringstream out;
        detail::emit_runtime_prelude(out);
        c_global_emitter globals(module);
        c_ssa_types types;
        for (const auto& function : module)
        {
            if (function.isDeclaration() &&
                (function.use_empty() || supported_intrinsic(&function)))
            {
                continue;
            }
            types.declare(function.getReturnType(), out);
            for (const auto& arg : function.args())
            {
                types.declare(arg.getType(), out);
            }
            for (const auto& block : function)
            {
                for (const auto& inst : block)
                {
                    types.declare(inst.getType(), out);
                    for (const auto& use : inst.operands())
                    {
                        types.declare(use->getType(), out);
                    }
                }
            }
        }
        out << "\n";
        for (const auto& function : module)
        {
            try
            {
                // Production modules declare a superset of runtime helpers.
                // An unused declaration has no observable execution or ABI.
                if (function.isDeclaration() &&
                    (function.use_empty() || supported_intrinsic(&function)))
                {
                    continue;
                }
                c_function_emitter(function, out, globals, types).prototype();
            }
            catch (const std::exception& ex)
            {
                reject(function.getName().str() + ": " + ex.what());
            }
        }
        out << "\n";
        globals.emit(out);
        for (const auto& function : module)
        {
            try
            {
                if (!function.isDeclaration())
                {
                    c_function_emitter(function, out, globals, types).emit();
                }
            }
            catch (const std::exception& ex)
            {
                reject(function.getName().str() + ": " + ex.what());
            }
        }
        output = out.str();
        error.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}
}
