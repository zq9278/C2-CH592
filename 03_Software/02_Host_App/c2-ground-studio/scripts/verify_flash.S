.text
.globl _start
_start:
 csrci mstatus, 8
 li a0,0x20004f00
 lw a1,0(a0)
 lw a2,4(a0)
 li a3,0x811c9dc5
 li a4,0x01000193
1:
 lw a5,0(a1)
 xor a3,a3,a5
 mul a3,a3,a4
 addi a1,a1,4
 addi a2,a2,-4
 bnez a2,1b
 sw a3,8(a0)
 ebreak
 j .
