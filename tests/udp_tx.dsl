%define HOST 127.0.0.1
%define PORT 9000
%set MIN_LEN 64
%set MAX_LEN 1472
%set MIN_DELAY 10
%set MAX_DELAY 100
%set LOOPS 1000

loop main {
  count = 0
  while (count < ${LOOPS}) {
    len     = rand_int(${MIN_LEN}, ${MAX_LEN})
    payload = rand_bytes(len)
    udp.send(payload, ${PORT})

    delay_ms = rand_int(${MIN_DELAY}, ${MAX_DELAY})
    sleep(delay_ms)

    count = count + 1
  }
}
