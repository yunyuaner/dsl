loop main {
  if (udp.ready()) {
    payload = rand_bytes(10)
  } else {
    payload = rand_bytes(5)
  }

  while (payload_len) {
    udp.send(payload)
    payload_len = payload_len - 1
  }
}
