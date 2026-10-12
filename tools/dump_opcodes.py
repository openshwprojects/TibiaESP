import struct

with open("Tibia 7.7/Tibia.exe", "rb") as f:
    data = f.read()

index_table_offset = 0x39888
jump_table_offset = 0x39790
default_dest = 0x439245

for opcode in range(0x0A, 0x0A + 0xCB):
    idx = opcode - 0x0A
    target_idx = data[index_table_offset + idx]
    dest = struct.unpack("<I", data[jump_table_offset + target_idx * 4 : jump_table_offset + target_idx * 4 + 4])[0]
    status = "UNKNOWN_DEFAULT" if dest == default_dest else hex(dest)
    if opcode in (0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x96, 0x97, 0xA0, 0xB4) or not status.startswith("UNK"):
        print(f"Opcode 0x{opcode:02X}: target={target_idx} dest={status}")
