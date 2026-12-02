define void @reference_i128(ptr %out, ptr %left, ptr %right) {
entry:
  %a = load i128, ptr %left, align 1
  %b = load i128, ptr %right, align 1
  %sum = add i128 %a, %b
  %mul = mul i128 %a, %b
  %shift = lshr i128 %a, 65
  %x = xor i128 %sum, %mul
  %sar = ashr i128 %a, 65
  %low = trunc i128 %b to i64
  %signed = sext i64 %low to i128
  %unsigned = zext i64 %low to i128
  %less = icmp slt i128 %a, %b
  %chosen = select i1 %less, i128 %signed, i128 %unsigned
  %mask = xor i128 %chosen, 170141183460469231731687303715884105728
  %mix = xor i128 %x, %shift
  %mix2 = xor i128 %mix, %sar
  %result = xor i128 %mix2, %mask
  store i128 %result, ptr %out, align 1
  ret void
}
