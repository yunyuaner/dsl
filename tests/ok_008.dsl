loop main {
  payload = rand_bytes(4)
  b0 = byte_at(payload, 0)
  printf("b0=%d len=%d", b0, len(payload))
}
