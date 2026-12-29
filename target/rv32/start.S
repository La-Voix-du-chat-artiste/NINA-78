# start.S — RV32 bare-metal boot stub for QEMU virt (0x80000000).
#
# Sets sp, zeroes .bss, calls rv32_main and signals pass/fail through the
# QEMU virt sifive_test device (0x100000). A trap handler prints "TRAP" on
# the 16550 UART and exits with failure so kernel/fixture bugs are visible.

    .section .text.init
    .globl _start
    .type _start, @function
_start:
    .option push
    .option norelax
    la gp, __global_pointer$
    .option pop
    la sp, _stack_top

    # zero .bss
    la t0, __bss_start
    la t1, __bss_end
1:
    bgeu t0, t1, 2f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
2:
    la t0, trap_entry
    csrw mtvec, t0

    call rv32_main
    # a0 = 0 -> PASS (0x5555), otherwise FAIL (0x3333)
    li t0, 0x100000
    bnez a0, 3f
    li t1, 0x5555
    sw t1, 0(t0)
4:
    j 4b
3:
    li t1, 0x3333
    sw t1, 0(t0)
    j 4b

    .section .text
    .align 2
    .globl trap_entry
    .type trap_entry, @function
trap_entry:
    # print "TRAP\n" to UART0 (0x10000000) if the FIFO accepts it
    li t0, 0x10000000
    li t1, 'T'
    sb t1, 0(t0)
    li t1, 'R'
    sb t1, 0(t0)
    li t1, 'A'
    sb t1, 0(t0)
    li t1, 'P'
    sb t1, 0(t0)
    li t1, '\n'
    sb t1, 0(t0)
    li t0, 0x100000
    li t1, 0x3333
    sw t1, 0(t0)
trap_loop:
    j trap_loop

    .section .note.GNU-stack,"",@progbits
