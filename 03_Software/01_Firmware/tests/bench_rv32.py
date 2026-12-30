"""From a CMake build directory run python ../tests/bench_rv32.py with unicorn installed."""
import json
from pathlib import Path
import shlex
import subprocess
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_MEM_READ
from unicorn.riscv_const import UC_RISCV_REG_PC, UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_A0

root = Path(__file__).resolve().parents[1]
db = json.loads(Path('compile_commands.json').read_text())
item = next(row for row in db if row['file'].replace('\\', '/').endswith('/link/rx_manager.c'))
args = [a.strip('"') for a in shlex.split(item['command'], posix=False)]
tool = args[0].rsplit('gcc',1)[0]
opts = args[:args.index('-o')] + ['-I'+str(root/'apps/rc_ch592x'), '-I'+str(root/'bsp/board_rc_v2'),
        '-nostartfiles','-Wl,--gc-sections,--no-relax,-e,main,-Ttext=0x10000','--specs=nosys.specs']
# Freestanding tests return the first failing C line, without requiring stdout.
shim = Path('test_assert.h')
shim.write_text('#include <assert.h>\n#include <stdio.h>\n#undef assert\n'
                'static int failed;\n#define assert(x) do { if (!(x) && !failed) failed=__LINE__; } while (0)\n'
                '#define puts(x) ((void)0)\n')
for name, sources in {
    'buttons':['apps/rc_ch592x/input/switch_key.c'],
    'radio':['apps/fc_ch592f/link/rx_manager.c','apps/rc_ch592x/link/tx_rf_phy.c','common/core/scheduler.c',
             'common/protocol/rf_protocol.c','common/protocol/crsf_protocol.c','common/math/fp_math.c','common/math/filter.c'],
    'estop':['apps/fc_ch592f/state/fc_state.c'],
    'stick_calibration':['apps/rc_ch592x/input/stick_input.c','common/math/fp_math.c',
                         'common/protocol/rf_protocol.c','common/protocol/msp_cli.c']
}.items():
    src = (root/'tests'/(name+'.c')).read_text(encoding='utf-8-sig')
    src = src.replace('#include <assert.h>', '#include "test_assert.h"')
    src = src.replace('int main(void) {', 'static int run_test(void) {')
    src = src[:src.rfind('}')] + 'return 0;\n}\nint main(void){run_test();return failed;}\n'
    Path(name+'_test.c').write_text(src)
    base = name+'_test'
    subprocess.run(opts + [base+'.c'] + [str(root/f) for f in sources] + ['-lm','-o',base+'.elf'],check=True)
    subprocess.run([tool+'objcopy','-O','binary',base+'.elf',base+'.bin'],check=True)
    symbols = subprocess.check_output([tool+'nm',base+'.elf'],text=True).splitlines()
    main = next(int(line.split()[0],16) for line in symbols if line.endswith(' main'))
    cpu = Uc(UC_ARCH_RISCV,UC_MODE_RISCV32)
    cpu.mem_map(0,0x100000)
    if name == 'radio':
        # RC waits against the low 32 bits of the running 60 MHz SysTick.
        # Cross rollover on the first send without wall-clock dependencies.
        cpu.mem_map(0xe000f000, 4096)
        def advance_counter(uc, access, addr, size, value, counter):
            counter[0] = (counter[0] + 600) & 0xffffffff
            uc.mem_write(addr, counter[0].to_bytes(4, 'little'))
        cpu.hook_add(UC_HOOK_MEM_READ, advance_counter, [0xffffe000],
                     begin=0xe000f008, end=0xe000f008)
    cpu.mem_write(0x10000,Path(base+'.bin').read_bytes())
    cpu.reg_write(UC_RISCV_REG_SP,0xf0000)
    cpu.reg_write(UC_RISCV_REG_RA,0xe0000)
    cpu.emu_start(main,0xe0000,count=50000000 if name == "radio" else 10000000)
    assert cpu.reg_read(UC_RISCV_REG_PC)==0xe0000, name+' did not finish'
    line=cpu.reg_read(UC_RISCV_REG_A0)
    assert line==0, f'{name}.c failed at line {line}'
    print('PASS', name)
