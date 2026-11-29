define void @reference_i128(ptr %out, ptr %left, ptr %right) {
entry:
  %a = load i128, ptr %left, align 1
  %b = load i128, ptr %right, align 1
  %sum = add i128 %a, %b
  %mul = mul i128 %a, %b
  %shift = lshr i128 %a, 65
  %x = xor i128 %sum, %mul
  %result = xor i128 %x, %shift
  store i128 %result, ptr %out, align 1
  ret void
}
