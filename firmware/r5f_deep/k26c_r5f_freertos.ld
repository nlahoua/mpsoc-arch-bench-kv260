/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
ENTRY(_boot)

MEMORY
{
    ATCM (rx)  : ORIGIN = 0x00000000, LENGTH = 64K
    BTCM (rwx) : ORIGIN = 0x00020000, LENGTH = 60K
    MBOX (rw)  : ORIGIN = 0x0002F000, LENGTH = 4K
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
        . += 4K;
        _stack_top = .;
        . += 4K;
        _svc_stack_top = .;
        . += 2K;
        _irq_stack_top = .;
    } > BTCM :btcm

    .k26c_r5f_mbox 0x0002F000 (NOLOAD) : {
        KEEP(*(.k26c_r5f_mbox))
    } > MBOX :NONE

    /DISCARD/ : {
        *(.comment)
        *(.ARM.exidx*)
        *(.ARM.extab*)
    }
}
