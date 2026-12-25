/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A wait instruction must not stop a user-mode program. */
int main(void)
{
    asm volatile(".long 0x7c00003c");   /* wait, ISA v3.0 encoding, WC=0 */
    return 0;
}
