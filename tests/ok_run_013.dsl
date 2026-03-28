// hex and octal integer literals
print(0xFF)       // 255
print(0x10)       // 16
print(0xDEAD)     // 57005
print(0o7)        // 7
print(0o10)       // 8
print(0o777)      // 511
print(0x0)        // 0
print(0o0)        // 0

// used in arithmetic
a = 0xFF + 1
print(a)          // 256

b = 0o10 * 2
print(b)          // 16

// comparison
if (0x0A == 10) {
  print(1)
} else {
  print(0)
}
if (0o12 == 10) {
  print(1)
} else {
  print(0)
}
