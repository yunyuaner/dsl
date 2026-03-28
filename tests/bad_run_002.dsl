// Runtime error: byte_at index out of bounds
data = rand_bytes(4)
b = byte_at(data, 100)
print(b)
