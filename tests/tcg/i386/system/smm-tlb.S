/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SeaBIOS sets SMBASE to 0xa0000.  In real mode the VGA window and
 * the SMI entry point share a linear address and a TCG MMU index.
 */
        .code16
        .text
        .globl _start
_start:
        cli
        xorw    %ax, %ax
        movw    %ax, %ss
        movw    $0x7c00, %sp
        movw    $0x13, %ax
        int     $0x10                   /* VGA mode 13h */

        /* A stale VGA fetch decodes ff ff as #UD.  Fail without looping. */
        cli
        xorw    %ax, %ax
        movw    %ax, %ds
        movw    $(0x7c00 + fail - _start), 6 * 4
        movw    %ax, 6 * 4 + 2

        movl    $0x34, %ecx             /* MSR_SMI_COUNT */
        rdmsr
        movl    %eax, %ebx
        movw    $0xa000, %ax
        movw    %ax, %es
        movw    $0xffff, %es:0x8000     /* Cache the normal VGA mapping. */
        xorb    %al, %al
        outb    %al, $0xb2              /* Trigger an SMI via PIIX4 APMC. */

        /* An ignored APMC write must not count as success. */
        rdmsr
        cmpl    %ebx, %eax
        je      fail
        cmpw    $0xffff, %es:0x8000     /* Back in the normal address space. */
        jne     fail

        movw    $0x604, %dx             /* ACPI poweroff */
        movw    $0x2000, %ax
        outw    %ax, %dx
        hlt
fail:
        movb    $1, %al
        outb    %al, $0xf4              /* isa-debug-exit */
        hlt

        .org    510
        .word   0xaa55
