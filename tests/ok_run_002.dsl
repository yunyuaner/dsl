// Sum 1..10 with while loop; verify result with if
x = 0
i = 1
while (i <= 10) {
  x = x + i
  i = i + 1
}
print(x)
ok = (x == 55)
print(ok)
