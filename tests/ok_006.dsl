// Comprehensive feature coverage
loop main {
  counter = 0
  payload = rand_bytes(8)
  limit   = rand_int(2,5) + 1

  if (limit > 3 && !(counter)) {
    udp.send(payload)
  } else {
    payload = rand_bytes(limit)
  }

  while (counter < limit) {
    udp.send(payload)
    counter = counter + 1
  }

  checksum = crc32(payload)
  print(checksum, len(payload))
}
