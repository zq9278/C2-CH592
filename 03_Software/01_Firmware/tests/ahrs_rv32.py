"""Run from the CMake build directory with unicorn>=2.1 and the toolchain on PATH."""
import struct
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import (UC_RISCV_REG_A0, UC_RISCV_REG_GP, UC_RISCV_REG_PC,
                                 UC_RISCV_REG_RA, UC_RISCV_REG_SP)

elf = "apps/fc_ch592f/c2_fc_ch592f.elf"
lines = subprocess.check_output(["riscv-none-embed-nm", elf], text=True).splitlines()
symbols = {row[2]: int(row[0], 16) for row in map(str.split, lines) if len(row) == 3}
image = Path("c2_fc_ch592f.bin").read_bytes()
cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
ram = 0x20000000
cpu.mem_map(0, 0x80000)
cpu.mem_write(0, image)
cpu.mem_map(ram, 0x10000)
start = symbols["_highcode_lma"]
end = symbols["_highcode_vma_end"]
cpu.mem_write(ram, image[start:start + end - ram])
cpu.mem_write(end, image[symbols["_data_lma"]:])
cpu.reg_write(UC_RISCV_REG_GP, symbols["__global_pointer$"])
cpu.reg_write(UC_RISCV_REG_SP, ram + 0x8000)
state = ram + 0x9000
stop = 0x7fffc


def call(name, *args):
    for i, value in enumerate(args):
        cpu.reg_write(UC_RISCV_REG_A0 + i, value)
    cpu.reg_write(UC_RISCV_REG_RA, stop)
    cpu.emu_start(symbols[name], stop, count=15000)
    assert cpu.reg_read(UC_RISCV_REG_PC) == stop


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def step(gyro, acc=(0, 0, 0)):
    cpu.mem_write(state + 128, struct.pack("<6f", *gyro, *acc))
    call("mahony_update", state, state + 128, state + 140, bits(0.00125))
    return struct.unpack("<3f", cpu.mem_read(state + 36, 12))


if __name__ == "__main__":
    for axis in range(3):
        for rate in (-60, 60):
            call("mahony_init", state, bits(1.5), bits(0.05))
            expected = [rate if i == axis else 0 for i in range(3)]
            for _ in range(800):
                angles = step(expected)
            assert all(abs(a - b) < 0.02 for a, b in zip(angles, expected)), angles

    call("mahony_init", state, bits(1.5), bits(0.05))
    for _ in range(3200):
        angles = step((0, 0, 0), (0, -0.5, -0.8660254))
    assert abs(angles[0] - 30) < 1, angles
    print("PASS: six signed rotations and static tilt convergence")
