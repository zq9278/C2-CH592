"""Run from the CMake build directory with unicorn>=2.1 and the toolchain on PATH."""
import struct
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import (UC_RISCV_REG_A0, UC_RISCV_REG_GP, UC_RISCV_REG_PC,
                                 UC_RISCV_REG_RA, UC_RISCV_REG_SP)

elf = "apps/rc_ch592x/c2_rc_ch592x.elf"
lines = subprocess.check_output(["riscv-none-embed-nm", elf], text=True).splitlines()
symbols = {row[2]: int(row[0], 16) for row in map(str.split, lines) if len(row) == 3}
image = Path("c2_rc_ch592x.bin").read_bytes()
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



# Simulate time and the ADC in an isolated copy of the linked RC firmware.
# Stop at the shutdown call without emulating any power-control registers.
from unicorn import UC_HOOK_CODE
def fake_read(uc, address, size, user):
    uc.reg_write(UC_RISCV_REG_A0, now if address == symbols["c2_millis"] else 3900)
    uc.reg_write(UC_RISCV_REG_PC, uc.reg_read(UC_RISCV_REG_RA))

for name in ("c2_millis", "hal_rc_vbat_read_mv"):
    cpu.hook_add(UC_HOOK_CODE, fake_read, begin=symbols[name], end=symbols[name])
shutdown = symbols["do_soft_shutdown"]
cpu.hook_add(UC_HOOK_CODE, lambda uc, *args: uc.emu_stop(), begin=shutdown, end=shutdown)
for last in (5000, 0xfffff000):
    cpu.mem_write(symbols["s_last_activity_ms"], struct.pack("<I", last))
    for elapsed in (0, 300000, 1499999, 1500000, 1500100):
        now = (last + elapsed) & 0xffffffff
        for arm, cal, fc in ((0, 0, 2), (1, 0, 2), (0, 1, 2), (0, 0, 3), (0, 0, 4)):
            cpu.mem_write(symbols["s_rf"], b"\x01")
            cpu.mem_write(symbols["s_rf"] + 9, bytes([fc]))
            cpu.mem_write(symbols["s_cmd"] + 8, bytes([arm]))
            cpu.mem_write(symbols["s_calib_wizard_mode"], bytes([cal]))
            cpu.reg_write(UC_RISCV_REG_RA, stop)
            cpu.emu_start(symbols["task_power_10hz"], stop, count=15000)
            expected = shutdown if elapsed >= 1500000 and not arm and not cal and fc == 2 else stop
            assert cpu.reg_read(UC_RISCV_REG_PC) == expected, (elapsed, arm, cal)
print("PASS: 25-minute idle shutdown boundary, armed/calibration inhibit, millis wrap")

# Drive the actual 50 Hz HMI with a fake PB12 input and no electrical outputs.
buttons = 0
def peripheral(uc, address, size, unused):
    if address == symbols["hal_rc_read_buttons_raw"]:
        uc.reg_write(UC_RISCV_REG_A0, buttons)
    uc.reg_write(UC_RISCV_REG_PC, uc.reg_read(UC_RISCV_REG_RA))

for name in ("hal_rc_read_buttons_raw", "hal_rc_led_md_pwm", "hal_rc_led_rf", "rc_led_update_50hz",
             "hal_rc_buzzer_tone", "rc_rf_flight"):
    cpu.hook_add(UC_HOOK_CODE, peripheral, begin=symbols[name], end=symbols[name])

def run(name):
    cpu.reg_write(UC_RISCV_REG_RA, stop)
    cpu.emu_start(symbols[name], stop, count=15000)
    return cpu.reg_read(UC_RISCV_REG_PC)

cpu.mem_write(symbols["s_calib_wizard_mode"], bytes(1))
cpu.mem_write(symbols["s_cmd"], bytes(16))
assert run("rc_keys_init") == stop
for now in range(2000, 8000, 20):
    # Three holds. First with ARM up, then FC reporting failsafe, then locked.
    buttons = int(2020 <= now < 3700)
    if 2100 <= now < 3600 or 4000 <= now < 5500 or now >= 6000:
        buttons |= 4
    cpu.mem_write(symbols["s_rf"] + 9, bytes([4 if 4000 <= now < 5500 else 2]))
    pc = run("task_hmi_50hz")
    if pc == shutdown:
        assert now == 7220, now
        break
    assert pc == stop
else:
    raise AssertionError("SW4 did not trigger shutdown")
print("PASS: long hold denied with ARM and FC failsafe, accepted when locked")
