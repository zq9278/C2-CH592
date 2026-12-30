"""Exercise the linked FC config reader with simulated v2/v3 DataFlash records."""
import zlib
from ahrs_rv32 import cpu, symbols, call, struct
from unicorn import UC_HOOK_CODE
from unicorn.riscv_const import UC_RISCV_REG_A0, UC_RISCV_REG_RA, UC_RISCV_REG_PC

cfg = symbols["g_fc_cfg"]
slots = {0: b"", 4096: b""}


def mock(uc, addr, size, unused):
    if addr == symbols["FLASH_EEPROM_CMD"]:
        cmd, pos, ptr, length = [uc.reg_read(UC_RISCV_REG_A0+i) for i in range(4)]
        assert cmd == 11
        uc.mem_write(ptr, slots[pos].ljust(length, b"\xff")[:length])
        uc.reg_write(UC_RISCV_REG_A0, 0)
    else:
        uc.mem_write(uc.reg_read(UC_RISCV_REG_A0), b"\x12\x23\x34\x45\x56\x67")
    uc.reg_write(UC_RISCV_REG_PC, uc.reg_read(UC_RISCV_REG_RA))


def record(ver, seq, payload):
    return struct.pack("<IHHII", 0x43324643, ver, len(payload), seq, zlib.crc32(payload)) + payload


def load():
    call("fc_config_load")
    return bytes(cpu.mem_read(cfg, 120))


for name in ("c2_get_mac", "FLASH_EEPROM_CMD"):
    cpu.hook_add(UC_HOOK_CODE, mock, begin=symbols[name], end=symbols[name])
defaults = load()
assert defaults[20] == 7  # D5 and six external LEDs
assert defaults[-2:] == bytes([13, 13])
old = bytearray(defaults[:-2])
old[:7] = struct.pack("<BIH", 1, 0x487e8919, 0xf48a)
old[19] = 1
old[27:31] = struct.pack("<f", 2.25)
old = bytes(old)
slots[0] = record(2, 41, old)
assert load() == old + bytes([13, 13])
new = old + bytes([5, 10])
slots[4096] = record(3, 42, new)
assert load() == new
slots[4096] = slots[4096][:-1] + b"\x00"
assert load() == old + bytes([13, 13])
slots[4096] = record(3, 43, old + bytes([0, 14]))
assert load() == old + bytes([13, 13])
print("PASS: v2 pairing, PID and layout retained, v3 levels, CRC fallback and invalid IDs")

for ver, payload in ((2, old), (3, new)):
    for count in (0, 1, 2, 6, 7, 8, 9, 255):
        stored = payload[:20] + bytes([count]) + payload[21:]
        slots[0], slots[4096] = record(ver, 44, stored), b""
        expected = bytearray(payload if ver == 3 else payload + defaults[-2:])
        expected[20] = count if 2 <= count <= 8 else 7
        assert load() == expected, (ver, count)
print("PASS: v2/v3 single-LED migration, custom strip sizes and invalid counts")

# Exercise the linked startup encoder with simulated GPIO, timer and PFIC registers.
cpu.mem_map(0x40000000, 0x10000)
cpu.mem_map(0xe000e000, 0x2000)
call("ws2812_fx_init", defaults[20])
start = symbols["s_dma_buf"]
grb = (20 << 16) | 40  # Startup RGB (0, 20, 40)
pixel = [48 if grb & (1 << bit) else 22 for bit in range(23, -1, -1)]
frame = pixel * 7 + [0] * 48
assert bytes(cpu.mem_read(start, 4 * len(frame))) == struct.pack("<216I", *frame)
begin, end = struct.unpack("<H2xH", cpu.mem_read(0x40002418, 6))
assert begin == start & 0xffff and end - begin == 4 * len(frame)
print("PASS: TMR1 DMA spans seven GRB pixels and 48 reset slots")
