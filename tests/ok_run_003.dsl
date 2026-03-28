// len() and byte_at(): verify size and per-byte range
data = rand_bytes(8)
print(len(data))
b0 = byte_at(data, 0)
b7 = byte_at(data, 7)
ok0 = (b0 >= 0) && (b0 <= 255)
ok7 = (b7 >= 0) && (b7 <= 255)
print(ok0)
print(ok7)
