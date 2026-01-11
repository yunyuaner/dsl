%define NAME udp
%set LEN 5 + 1

loop ${NAME} {
  payload = rand_bytes(${LEN})
}
