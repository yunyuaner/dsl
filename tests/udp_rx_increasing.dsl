// Validate that each received UDP payload is an increasing byte sequence starting at 0.
%define HOST 127.0.0.1
%define PORT 9001
%set MAX_LEN 2048
%set TIMEOUT_MS 0
// 0 = block until packet arrives

loop main {
  pkt = udp.recv(${MAX_LEN}, ${TIMEOUT_MS}, ${PORT})
  plen = len(pkt)
  if (plen == 0) {
    // Timeout or empty datagram
    continue
  }

  idx = 0
  ok = 1
  while (idx < plen) {
    val = byte_at(pkt, idx)
    if (val != idx) {
      printf("mismatch idx=%d expected=%d got=%d len=%d\n", idx, idx, val, plen)
      ok = 0
      break
    }
    idx = idx + 1
  }

  if (ok) {
    printf("sequence ok len=%d\n", plen)
  }
}
