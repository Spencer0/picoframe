// First code to run. U-Boot jumps here with the memory-management unit off, at an
// address of its choosing, with r2 pointing at the hardware description.
#include "board.h"
    .syntax unified
    .arch_extension virt
    .arch_extension sec
    .section .start, "ax"
    .arm
    .global _start
_start:
    b reset
    .rept 8
    nop
    .endr
    .word 0x016f2818            // looks like a Linux zImage, in case U-Boot checks
    .word 0
    .word _image_end - _start
    .ascii "FROS"
    .global build_time
build_time:
#ifdef VIRT
    .word 1798475340            // Monday 28 December 2026, 16:29
#else
    .word 0                     // the packer writes the local time here
#endif
    // Where the makers' programs for the touch and Wi-Fi chips are. A system built on GitHub has room
    // for them but not the programs themselves: see plat_run in kernel.c.
    .word touch_fw - _start, touch_fw_end - touch_fw, wifi_fw - _start, 65141

reset:
    mov r8, r0
    mov r9, r1
    mov r10, r2
    mrs r11, cpsr               // remembered for the log
    and r0, r11, #0x1f
    cmp r0, #0x1a               // hypervisor mode? step down to the normal kernel mode
    bne 1f
    mov r0, #0x1d3
    msr spsr_hyp, r0
    adr r0, 1f
    msr elr_hyp, r0
    eret
1:  cpsid aif, #0x13

    mrc p15, 0, r12, c1, c0, 0  // also for the log
    bic r0, r12, #0x1000        // instruction cache off
    bic r0, r0, #0x7            // data cache, alignment checks and memory management off
    mcr p15, 0, r0, c1, c0, 0
    isb
    ldr sp, =_stack             // plain memory; whatever stack we came with may be unusable
    bl flush_caches
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0   // instruction cache on early: copying and clearing are slow without
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #0x1000
    mcr p15, 0, r0, c1, c0, 0
    isb

    // Move to the address we were linked for, whichever way does not overwrite itself.
    adr r0, _start
    ldr r1, =_start
    ldr r2, =_image_end
    sub r2, r2, r1
    cmp r0, r1
    beq 4f
    bhi 3f
2:  subs r2, r2, #4
    ldr r3, [r0, r2]
    str r3, [r1, r2]
    bne 2b
    b 4f
3:  ldr r3, [r0], #4
    str r3, [r1], #4
    subs r2, r2, #4
    bne 3b
4:  dsb
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0   // forget old instructions
    mcr p15, 0, r0, c7, c5, 6
    dsb
    isb
    ldr pc, =5f
5:
    ldr r0, =_bss
    ldr r1, =_bss_end
    mov r2, #0
6:  cmp r0, r1
    strlo r2, [r0], #4
    blo 6b

    ldr r0, =vectors
    mcr p15, 0, r0, c12, c0, 0
    ldr r0, =_fault_stack
    cps #0x17                   // the fault modes share a stack; none of them returns
    mov sp, r0
    cps #0x1b
    mov sp, r0
    cps #0x12
    mov sp, r0
    cps #0x11
    mov sp, r0
    cps #0x13
    ldr sp, =_stack

    mrc p15, 0, r0, c1, c0, 2   // floating point and NEON on
    orr r0, r0, #0xf00000
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0

    push {r8, r9, r10, r11, r12, lr}
    mov r0, sp
    bl kmain
    b .

// Starts another kernel, r0, that was put in memory. It is told r1 as the hardware description.
    .global jump_to
jump_to:
    mov r4, r0
    mov r5, r1
    cpsid aif
    bl flush_caches             // while they still work, so that nothing is written back later
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #0x1800         // no writing to memory from here on, until all of it is off
    bic r0, r0, #0x7
    mcr p15, 0, r0, c1, c0, 0
    isb
    mov r0, #0
    mcr p15, 0, r0, c8, c7, 0
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c7, c5, 6
    dsb
    isb
    mov r1, #0
    mov r2, r5
    bx r4

// Clean and invalidate every cache level by set and way.
    .global flush_caches
flush_caches:
    push {r4-r11, lr}
    dmb
    mrc p15, 1, r0, c0, c0, 1   // CLIDR
    ands r3, r0, #0x7000000
    lsr r3, r3, #23
    beq 5f
    mov r10, #0
1:  add r2, r10, r10, lsr #1
    lsr r1, r0, r2
    and r1, r1, #7
    cmp r1, #2
    blt 4f
    mcr p15, 2, r10, c0, c0, 0
    isb
    mrc p15, 1, r1, c0, c0, 0
    and r2, r1, #7
    add r2, r2, #4
    ldr r4, =0x3ff
    ands r4, r4, r1, lsr #3
    clz r5, r4
    ldr r7, =0x7fff
    ands r7, r7, r1, lsr #13
2:  mov r9, r4
3:  orr r11, r10, r9, lsl r5
    orr r11, r11, r7, lsl r2
    mcr p15, 0, r11, c7, c14, 2
    subs r9, r9, #1
    bge 3b
    subs r7, r7, #1
    bge 2b
4:  add r10, r10, #2
    cmp r3, r10
    bgt 1b
5:  mov r10, #0
    mcr p15, 2, r10, c0, c0, 0
    dsb
    isb
    pop {r4-r11, pc}

    .balign 32
vectors:
    b reset_vector
    b undefined
    b supervisor
    b prefetch
    b data
    b unused
    b irq
    b fiq

    .macro fault name, number, back
\name:
    sub lr, lr, #\back
    push {r0-r12, lr}
    mrs r2, spsr
    mov r0, #\number
    mov r1, sp
    b kfault
    .endm
    fault reset_vector, 0, 0
    fault undefined, 1, 4
    fault supervisor, 2, 4
    fault prefetch, 3, 4
    fault data, 4, 8
    fault unused, 5, 0
    fault irq, 6, 4
    fault fiq, 7, 4
    .ltorg

    .section .rodata.touch, "a"
    .balign 4
    .global touch_fw, touch_fw_end
touch_fw:
#ifdef PUBLIC
    .fill 19932, 1, 0
#else
    .incbin "build/touch_fw.bin"  // from tools-src/touchfw.py
#endif
touch_fw_end:
