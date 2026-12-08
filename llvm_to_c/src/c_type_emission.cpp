#include "c_type_emission.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/Module.h>

#include <set>
#include <sstream>
#include <stdexcept>

namespace llvm_to_c::detail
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

std::string wide(const std::string& value, unsigned bits)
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

c_global_emitter::c_global_emitter(const llvm::Module& module)
    : m_module(module)
{
    unsigned index = 0u;
    for (const auto& global : module.globals())
    {
        m_names.emplace(&global, "llvm_to_c_global_" + std::to_string(index++));
    }
}

std::string c_global_emitter::address(const llvm::GlobalVariable& global) const
{
    return "((void *)&" + m_names.at(&global) + ")";
}

void c_global_emitter::emit(std::ostringstream& out)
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

std::string c_global_emitter::type_name(llvm::Type* type, std::ostringstream& out)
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

std::string c_global_emitter::initializer(const llvm::Constant* constant) const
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

void c_ssa_types::declare(const llvm::Type* type, std::ostringstream& out)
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

std::string c_ssa_types::name(const llvm::Type* type) const
{
    if (!type->isAggregateType() && !type->isVectorTy())
    {
        return c_type(type);
    }
    return m_names.at(type);
}

std::string c_ssa_types::convert(const llvm::Type* type, const std::string& expression) const
{
    return (type->isAggregateType() || type->isVectorTy()) ?
        "(" + expression + ")" : narrow(type, expression);
}

std::string c_ssa_types::member(const llvm::Type* type, llvm::ArrayRef<unsigned> indices)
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

}
