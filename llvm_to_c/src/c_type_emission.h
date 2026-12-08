#pragma once

#include <llvm/ADT/ArrayRef.h>

#include <cstdint>
#include <iosfwd>
#include <map>
#include <string>

namespace llvm
{
class Constant;
class ConstantInt;
class DataLayout;
class FixedVectorType;
class Function;
class GlobalVariable;
class Module;
class Type;
}

namespace llvm_to_c::detail
{
[[noreturn]] void reject(const std::string& message);
unsigned width(const llvm::Type* type);
bool is_pointer(const llvm::Type* type);
const llvm::FixedVectorType* vector_type(const llvm::Type* type);
uint64_t storage_size(llvm::Type* type, const llvm::DataLayout& layout);
uint64_t gep_stride(llvm::Type* type, const llvm::DataLayout& layout);
std::string c_type(const llvm::Type* type);
std::string literal(uint64_t value);
std::string integer_literal(const llvm::ConstantInt& constant);
std::string sign_bit(unsigned bits);
std::string narrow(const llvm::Type* type, const std::string& value);
std::string wide(const std::string& value, unsigned bits = 64u);
std::string symbol(const llvm::Function& function);

class c_global_emitter
{
public:
    explicit c_global_emitter(const llvm::Module& module);

    std::string address(const llvm::GlobalVariable& global) const;

    void emit(std::ostringstream& out);

private:
    std::string type_name(llvm::Type* type, std::ostringstream& out);

    std::string initializer(const llvm::Constant* constant) const;

    const llvm::Module& m_module;
    std::map<const llvm::GlobalVariable*, std::string> m_names;
    std::map<const llvm::Type*, std::string> m_types;
};

// SSA aggregates are values, not C views of LLVM memory. In particular,
// a wrapped array is assignable and can participate in parallel PHI copies.
class c_ssa_types
{
public:
    void declare(const llvm::Type* type, std::ostringstream& out);

    std::string name(const llvm::Type* type) const;

    std::string convert(const llvm::Type* type, const std::string& expression) const;

    static std::string member(const llvm::Type* type, llvm::ArrayRef<unsigned> indices);

private:
    std::map<const llvm::Type*, std::string> m_names;
};

}
