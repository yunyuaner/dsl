// hexdump on empty bytes produces no output; crc pipeline on 16-byte buffer
empty = rand_bytes(0)
hexdump(empty)
print(len(empty))

buf = rand_bytes(16)
ok_len = (len(buf) == 16)
print(ok_len)
c = crc32(buf)
ok_crc = (c >= 0)
print(ok_crc)
