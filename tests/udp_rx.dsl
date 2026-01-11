%define HOST 127.0.0.1
%define PORT 9001
%set MAX_LEN 2048
%set TIMEOUT_MS 0
// 0 = block until packet arrives

loop main {
  // Blocking receive loop; iteration guard in interpreter prevents infinite hang
  while (1) {
    pkt = udp.recv(${MAX_LEN}, ${TIMEOUT_MS}, ${PORT})
    len_bytes = len(pkt)
    checksum  = crc32(pkt)
    if (len_bytes == 0) {
      // Timeout or empty datagram; skip noisy output
      continue
    }
    printf("len=%d crc=%x\n", len_bytes, checksum)
    hexdump(pkt)
  }
}
