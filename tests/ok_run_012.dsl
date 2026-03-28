// nested for loops + else if: multiplication table with annotations
for (i = 1; i <= 3; i = i + 1) {
  for (j = 1; j <= 3; j = j + 1) {
    p = i * j
    if (p == 1) {
      print(1)
    } else if (p <= 4) {
      print(2)
    } else {
      print(3)
    }
  }
}
