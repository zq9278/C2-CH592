/* C2-CH592 Startup Assembly (supports both WCH-Interrupt-fast and standard GCC INT_SOFT) */

    .section .init,"ax",@progbits
    .global _start
    .align  1
_start:
    j       handle_reset

    .section .vector,"ax",@progbits
    .align  1
_vector_base:
    .option norvc;

    .word   0
    .word   0
    .word   NMI_Handler
    .word   HardFault_Handler
    .word   0xF5F9BDA9
    .word   Ecall_M_Mode_Handler
    .word   0
    .word   0
    .word   Ecall_U_Mode_Handler
    .word   Break_Point_Handler
    .word   0
    .word   0
    .word   SysTick_Handler
    .word   0
    .word   SW_Handler
    .word   0
    /* External Interrupts */
    .word   TMR0_IRQHandler
    .word   GPIOA_IRQHandler
    .word   GPIOB_IRQHandler
    .word   SPI0_IRQHandler
    .word   BB_IRQHandler
    .word   LLE_IRQHandler
    .word   USB_IRQHandler
    .word   0
    .word   TMR1_IRQHandler
    .word   TMR2_IRQHandler
    .word   UART0_IRQHandler
    .word   UART1_IRQHandler
    .word   RTC_IRQHandler
    .word   ADC_IRQHandler
    .word   I2C_IRQHandler
    .word   PWMX_IRQHandler
    .word   TMR3_IRQHandler
    .word   UART2_IRQHandler
    .word   UART3_IRQHandler
    .word   WDOG_BAT_IRQHandler

    .option rvc;

    .section .vector_handler,"ax",@progbits
    .weak   NMI_Handler
    .weak   HardFault_Handler
    .weak   Ecall_M_Mode_Handler
    .weak   Ecall_U_Mode_Handler
    .weak   Break_Point_Handler
    .weak   SysTick_Handler
    .weak   SW_Handler
    .weak   TMR0_IRQHandler
    .weak   GPIOA_IRQHandler
    .weak   GPIOB_IRQHandler
    .weak   SPI0_IRQHandler
    .weak   BB_IRQHandler
    .weak   LLE_IRQHandler
    .weak   USB_IRQHandler
    .weak   TMR1_IRQHandler
    .weak   TMR2_IRQHandler
    .weak   UART0_IRQHandler
    .weak   UART1_IRQHandler
    .weak   RTC_IRQHandler
    .weak   ADC_IRQHandler
    .weak   I2C_IRQHandler
    .weak   PWMX_IRQHandler
    .weak   TMR3_IRQHandler
    .weak   UART2_IRQHandler
    .weak   UART3_IRQHandler
    .weak   WDOG_BAT_IRQHandler

NMI_Handler:
HardFault_Handler:
Ecall_M_Mode_Handler:
Ecall_U_Mode_Handler:
Break_Point_Handler:
SysTick_Handler:
SW_Handler:
TMR0_IRQHandler:
GPIOA_IRQHandler:
GPIOB_IRQHandler:
SPI0_IRQHandler:
BB_IRQHandler:
LLE_IRQHandler:
USB_IRQHandler:
TMR1_IRQHandler:
TMR2_IRQHandler:
UART0_IRQHandler:
UART1_IRQHandler:
RTC_IRQHandler:
ADC_IRQHandler:
I2C_IRQHandler:
PWMX_IRQHandler:
TMR3_IRQHandler:
UART2_IRQHandler:
UART3_IRQHandler:
WDOG_BAT_IRQHandler:
1:
    j       1b

    .section .handle_reset,"ax",@progbits
    .weak   handle_reset
    .align  1
handle_reset:
.option push
.option norelax
    la      gp, __global_pointer$
.option pop
    la      sp, _eusrstack

    /* Copy .highcode from Flash to RAM */
    la      a0, _highcode_lma
    la      a1, _highcode_vma_start
    la      a2, _highcode_vma_end
    bgeu    a1, a2, 2f
1:
    lw      t0, (a0)
    sw      t0, (a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    bltu    a1, a2, 1b

    /* Copy .data from Flash to RAM */
2:
    la      a0, _data_lma
    la      a1, _data_vma
    la      a2, _edata
    bgeu    a1, a2, 2f
1:
    lw      t0, (a0)
    sw      t0, (a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    bltu    a1, a2, 1b

    /* Clear .bss */
2:
    la      a0, _sbss
    la      a1, _ebss
    bgeu    a0, a1, 2f
1:
    sw      zero, (a0)
    addi    a0, a0, 4
    bltu    a0, a1, 1b

2:
    /* Pipeline & branch prediction control */
    li      t0, 0x1f
    csrw    0xbc0, t0

    /* Interrupt nesting (bit1) + Hardware push-pop stacking (bit0) */
#ifdef INT_SOFT
    /* Standard upstream GCC emits software prologue/epilogue: disable HW push-pop */
    li      t0, 0x2
#else
    /* WCH GCC interrupt("WCH-Interrupt-fast"): enable HW push-pop + nesting */
    li      t0, 0x3
#endif
    csrw    0x804, t0

    li      t0, 0x88
    csrw    mstatus, t0

    la      t0, _vector_base
    ori     t0, t0, 3
    csrw    mtvec, t0

    la      t0, main
    csrw    mepc, t0
    mret
