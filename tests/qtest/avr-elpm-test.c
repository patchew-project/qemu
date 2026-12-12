/*
 * QTest for AVR ELPM: the RAMPZ register must be part of the address,
 * so that program memory above 64 KiB can be read.  LD/ST must keep
 * using 16-bit addresses regardless of RAMPZ.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"

#define FLASH_FAR_OFFSET 0x20000    /* RAMPZ = 2, Z = 0 */

static const uint8_t code[] = {
    0x02, 0xe0,             /* ldi r16, 0x02                          */
    0x0b, 0xbf,             /* out 0x3b, r16   ; RAMPZ = 2            */
    0xe0, 0xe0,             /* ldi r30, 0x00                          */
    0xf0, 0xe0,             /* ldi r31, 0x00   ; Z = 0                */
    0x18, 0xe0,             /* ldi r17, 0x08                          */
    0x10, 0x93, 0xc1, 0x00, /* sts 0x00C1, r17 ; Enable tx            */
    0x16, 0xe0,             /* ldi r17, 0x06                          */
    0x10, 0x93, 0xc2, 0x00, /* sts 0x00C2, r17 ; Set the data bits    */
    0x86, 0x91,             /* elpm r24, Z     ; read 0x20000         */
    0x80, 0x93, 0xc6, 0x00, /* sts 0x00C6, r24 ; Output the byte      */
    0x25, 0xe5,             /* ldi r18, 0x55                          */
    0x20, 0x93, 0x00, 0x02, /* sts 0x0200, r18 ; Store in SRAM        */
    0xf2, 0xe0,             /* ldi r31, 0x02   ; Z = 0x0200           */
    0x30, 0x81,             /* ld r19, Z       ; RAMPZ is still 2     */
    0x30, 0x93, 0xc6, 0x00, /* sts 0x00C6, r19 ; Output the byte      */
    0xff, 0xcf,             /* rjmp .-2        ; Stop                 */
};

static void test_elpm_above_64k(void)
{
    g_autofree char *serialtmp = NULL;
    g_autofree char *flashtmp = NULL;
    g_autofree uint8_t *flash = g_malloc0(FLASH_FAR_OFFSET + 1);
    QTestState *qts;
    int fd;
    char out[3] = { 0 };
    int n = 0, tries;

    /* The byte at 0x20000 is what ELPM must return; code[0] is not 'T'. */
    memcpy(flash, code, sizeof(code));
    flash[FLASH_FAR_OFFSET] = 'T';

    fd = g_file_open_tmp("qtest-avr-elpm-fXXXXXX", &flashtmp, NULL);
    g_assert(fd != -1);
    g_assert(write(fd, flash, FLASH_FAR_OFFSET + 1) == FLASH_FAR_OFFSET + 1);
    close(fd);

    fd = g_file_open_tmp("qtest-avr-elpm-sXXXXXX", &serialtmp, NULL);
    g_assert(fd != -1);
    close(fd);

    qts = qtest_initf("-M arduino-mega-2560-v3 -bios %s -no-shutdown "
                      "-chardev file,id=serial0,path=%s "
                      "-serial chardev:serial0 -accel tcg",
                      flashtmp, serialtmp);
    unlink(flashtmp);

    fd = open(serialtmp, O_RDONLY);
    g_assert(fd != -1);
    for (tries = 0; tries < 3000 && n < 2; tries++) {
        if (read(fd, &out[n], 1) == 1) {
            n++;
        } else {
            g_usleep(10000);
        }
    }
    /* 'T': ELPM read 0x20000; 'U': LD via Z ignored RAMPZ */
    g_assert_cmpstr(out, ==, "TU");

    close(fd);
    unlink(serialtmp);
    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    if (!qtest_has_accel("tcg") || !qtest_has_machine("arduino-mega-2560-v3")) {
        g_test_skip("TCG or arduino-mega-2560-v3 not available");
        return 0;
    }
    qtest_add_func("avr/elpm-above-64k", test_elpm_above_64k);

    return g_test_run();
}
