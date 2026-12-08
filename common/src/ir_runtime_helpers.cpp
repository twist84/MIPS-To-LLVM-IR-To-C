#include "ir_runtime_helpers.h"

#include <string_view>

namespace mips::detail
{
namespace
{
constexpr std::string_view k_helpers = R"IR(declare {i32, i1} @llvm.sadd.with.overflow.i32(i32, i32)
declare {i32, i1} @llvm.ssub.with.overflow.i32(i32, i32)

; Same mapping as c_cpu::read/write: KUSEG/KSEG0/KSEG1, aligned, 2 MiB RAM
; mirrored through the first 8 MiB physical. Everything else (MMIO, faults)
; goes through the runtime slow path.
define internal i1 @mips_ram_ok(i32 %a, i32 %w) alwaysinline {
entry:
  %region = and i32 %a, -536870912
  %r0 = icmp eq i32 %region, 0
  %r8 = icmp eq i32 %region, -2147483648
  %ra = icmp eq i32 %region, -1610612736
  %r08 = or i1 %r0, %r8
  %rok = or i1 %r08, %ra
  %wm = sub i32 %w, 1
  %mis = and i32 %a, %wm
  %al = icmp eq i32 %mis, 0
  %phys = and i32 %a, 536870911
  %inr = icmp ult i32 %phys, 8388608
  %ok1 = and i1 %rok, %al
  %ok = and i1 %ok1, %inr
  ret i1 %ok
}

define internal ptr @mips_ram_ptr(ptr %c, i32 %a) alwaysinline {
entry:
  %ramp = getelementptr i8, ptr %c, i64 24
  %ram = load ptr, ptr %ramp
  %off = and i32 %a, 2097151
  %off64 = zext i32 %off to i64
  %p = getelementptr i8, ptr %ram, i64 %off64
  ret ptr %p
}

define internal i1 @mips_ld(ptr %c, i32 %a, i32 %w, ptr %out) alwaysinline {
entry:
  %ok = call i1 @mips_ram_ok(i32 %a, i32 %w)
  br i1 %ok, label %fast, label %slow
fast:
  %p = call ptr @mips_ram_ptr(ptr %c, i32 %a)
  switch i32 %w, label %b1 [ i32 4, label %b4
                             i32 2, label %b2 ]
b4:
  %v4 = load i32, ptr %p, align 1
  store i32 %v4, ptr %out
  ret i1 true
b2:
  %v2 = load i16, ptr %p, align 1
  %v2z = zext i16 %v2 to i32
  store i32 %v2z, ptr %out
  ret i1 true
b1:
  %v1 = load i8, ptr %p, align 1
  %v1z = zext i8 %v1 to i32
  store i32 %v1z, ptr %out
  ret i1 true
slow:
  %fpp = getelementptr i8, ptr %c, i64 40
  %fp = load ptr, ptr %fpp
  %cpup = getelementptr i8, ptr %c, i64 32
  %cpu = load ptr, ptr %cpup
  %r = call i32 %fp(ptr %cpu, i32 %a, i32 %w, ptr %out)
  %rb = icmp ne i32 %r, 0
  ret i1 %rb
}

define internal i1 @mips_st(ptr %c, i32 %a, i32 %w, i32 %v) alwaysinline {
entry:
  %ok = call i1 @mips_ram_ok(i32 %a, i32 %w)
  br i1 %ok, label %fast, label %slow
fast:
  %p = call ptr @mips_ram_ptr(ptr %c, i32 %a)
  switch i32 %w, label %b1 [ i32 4, label %b4
                             i32 2, label %b2 ]
b4:
  store i32 %v, ptr %p, align 1
  ret i1 true
b2:
  %v2 = trunc i32 %v to i16
  store i16 %v2, ptr %p, align 1
  ret i1 true
b1:
  %v1 = trunc i32 %v to i8
  store i8 %v1, ptr %p, align 1
  ret i1 true
slow:
  %fpp = getelementptr i8, ptr %c, i64 48
  %fp = load ptr, ptr %fpp
  %cpup = getelementptr i8, ptr %c, i64 32
  %cpu = load ptr, ptr %cpup
  %r = call i32 %fp(ptr %cpu, i32 %a, i32 %w, i32 %v)
  %rb = icmp ne i32 %r, 0
  ret i1 %rb
}

; c_cpu DIV/DIVU, including the R3000 divide-by-zero and overflow results.
define internal void @mips_divs(ptr %hi, ptr %lo, i32 %l, i32 %r) alwaysinline {
entry:
  %z = icmp eq i32 %r, 0
  br i1 %z, label %zero, label %nz
zero:
  %neg = icmp slt i32 %l, 0
  %q0 = select i1 %neg, i32 1, i32 -1
  store i32 %q0, ptr %lo
  store i32 %l, ptr %hi
  ret void
nz:
  %mn = icmp eq i32 %l, -2147483648
  %m1 = icmp eq i32 %r, -1
  %ovf = and i1 %mn, %m1
  br i1 %ovf, label %ov, label %norm
ov:
  store i32 %l, ptr %lo
  store i32 0, ptr %hi
  ret void
norm:
  %q = sdiv i32 %l, %r
  %m = srem i32 %l, %r
  store i32 %q, ptr %lo
  store i32 %m, ptr %hi
  ret void
}

define internal void @mips_divu(ptr %hi, ptr %lo, i32 %l, i32 %r) alwaysinline {
entry:
  %z = icmp eq i32 %r, 0
  br i1 %z, label %zero, label %nz
zero:
  store i32 -1, ptr %lo
  store i32 %l, ptr %hi
  ret void
nz:
  %q = udiv i32 %l, %r
  %m = urem i32 %l, %r
  store i32 %q, ptr %lo
  store i32 %m, ptr %hi
  ret void
}

)IR";
}

std::string helper_ir(const std::string& prefix)
{
    constexpr std::string_view marker = "@mips_";
    std::string ir(k_helpers);
    for (size_t pos = ir.find(marker); pos != std::string::npos;
         pos = ir.find(marker, pos + prefix.size() + 1))
    {
        ir.replace(pos + 1, marker.size() - 1, prefix);
    }
    return ir;
}
}
