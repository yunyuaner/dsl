// FizzBuzz 1-15: print 0=FizzBuzz 1=Fizz 2=Buzz 3=neither
i = 1
while (i <= 15) {
  fizz = ((i / 3) * 3 == i)
  buzz = ((i / 5) * 5 == i)
  if (fizz && buzz) {
    print(0)
  } else {
    if (fizz) {
      print(1)
    } else {
      if (buzz) {
        print(2)
      } else {
        print(3)
      }
    }
  }
  i = i + 1
}
