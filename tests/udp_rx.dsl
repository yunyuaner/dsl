%define HOST 127.0.0.1
%define PORT 9001
%set MAX_LEN 2048
%set TIMEOUT_MS 0
// 0 = block until packet arrives

loop main {
  // Receive in a loop with timeout; iteration guard in interpreter prevents infinite hang
  while (1) {
    pkt = udp.recv(${MAX_LEN}, ${TIMEOUT_MS}, ${PORT})
    len_bytes = len(pkt)
    checksum  = crc32(pkt)
    // Print length, crc32, and hex payload (print renders bytes as hex)
    print(len_bytes, checksum)
    hexdump(pkt)
  }
}
