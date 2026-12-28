/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
ENTRY(_boot)

MEMORY
{
    ATCM (rx)  : ORIGIN = 0x00000000, LENGTH = 128K
    BTCM (rwx) : ORIGIN = 0x00020000, LENGTH = 124K
    MBOX (rw)  : ORIGIN = 0x0003F000, LENGTH = 4K
}

PHDRS
{
    atcm PT_LOAD FLAGS(5);
    btcm PT_LOAD FLAGS(6);
}

SECTIONS
{
    .vectors 0x00000000 : {
        KEEP(*(.vectors))
    } > ATCM :atcm

    .text : {
        *(.boot)
        . = ALIGN(8);
        _arm_kern_start = .;
        KEEP(*(.text.kern_arm .text.kern_arm.*))
        . = ALIGN(8);
        _arm_kern_end = .;
        _thumb_kern_start = .;
        KEEP(*(.text.kern_thumb .text.kern_thumb.*))
        . = ALIGN(8);
        _thumb_kern_end = .;
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(8);
    } > ATCM :atcm

    .data : {
        . = ALIGN(8);
        _sdata = .;
        *(.data .data.*)
        . = ALIGN(8);
        _edata = .;
    } > BTCM :btcm

    .bss (NOLOAD) : {
        . = ALIGN(64);
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        _ebss = .;
    } > BTCM :btcm

    .stack (NOLOAD) : {
        . = ALIGN(16);
        _stack_bottom = .;
        . += 8K;
        _stack_top = .;
        . += 4K;
        _irq_stack_top = .;
        . += 2K;
        _fiq_stack_top = .;
    } > BTCM :btcm

    .k26c_r5f_mbox 0x0003F000 (NOLOAD) : {
        KEEP(*(.k26c_r5f_mbox))
    } > MBOX :NONE

    /DISCARD/ : {
        *(.comment)
        *(.ARM.exidx*)
        *(.ARM.extab*)
    }
}
