// crc32 and crc16: output must be non-negative integers
data = rand_bytes(4)
c32 = crc32(data)
c16 = crc16(data)
ok32 = (c32 >= 0)
ok16 = (c16 >= 0) && (c16 <= 65535)
print(ok32)
print(ok16)
print(len(data))
