import struct

with open("Tibia 7.7/Tibia.exe", "rb") as f:
    exe = f.read()

# In 7.7, the main packet parsing loop has cases for 0x8C, 0x8D, etc.
# Let's search for 0x8C followed by 0x8D or similar byte patterns.
# Or let's search for the jump table for switch(opcode).

# Let's search for 0x8C, 0x8D in byte sequences
candidates = []
for i in range(len(exe) - 10):
    # Looking for cmp al/cl/dl/reg, 0x8C or 0x8D
    # 3c 8c (cmp al, 0x8C), 80 f9 8c (cmp cl, 0x8C), 83 f8 8c (cmp eax, 0x8C)
    if exe[i:i+2] == b'\x3c\x8c' or exe[i:i+3] in (b'\x80\xf9\x8c', b'\x80\xfa\x8c', b'\x83\xf8\x8c'):
        candidates.append(i)

print("Candidates for 0x8C:", [hex(c) for c in candidates])

# Also let's search for where 0x8D is compared
candidates_8d = []
for i in range(len(exe) - 10):
    if exe[i:i+2] == b'\x3c\x8d' or exe[i:i+3] in (b'\x80\xf9\x8d', b'\x80\xfa\x8d', b'\x83\xf8\x8d'):
        candidates_8d.append(i)

print("Candidates for 0x8D:", [hex(c) for c in candidates_8d])

# Also let's search for 0x8E
candidates_8e = []
for i in range(len(exe) - 10):
    if exe[i:i+2] == b'\x3c\x8e' or exe[i:i+3] in (b'\x80\xf9\x8e', b'\x80\xfa\x8e', b'\x83\xf8\x8e'):
        candidates_8e.append(i)

print("Candidates for 0x8E:", [hex(c) for c in candidates_8e])
