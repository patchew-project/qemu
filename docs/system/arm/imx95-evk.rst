.. SPDX-License-Identifier: GPL-2.0-or-later
NXP i.MX 95 Evaluation Kit (``imx95-evk``)
==========================================

The ``imx95-evk`` machine models part of the i.MX95 EVK.

Supported devices
-----------------

The ``imx95-evk`` machine implements the following devices:

 * 6 Cortex-A55 cores
 * 1 Cortex-M33 core (System Manager)
 * Generic Interrupt Controller (GICv3) with an ITS
 * 8 Low Power UARTs (LPUART)
 * 3 uSDHC Storage Controllers (the first one takes an eMMC card, the others
   SD cards)
 * 5 Low Power Watchdogs (LP WDOG)
 * 8 Messaging Units (MU)
 * Clock Controller Module (CCM)
 * System Reset Controller (SRC)
 * Analog module (PLLs)

Unimplemented devices are modelled as RAM or left unimplemented currently.

Boot options
------------

The machine emulates the entire boot process of an i.MX95 SoC. This means
that in order to run, it needs an image that contains SM, SPL, ATF, U-Boot,
on top of the kernel and the rootfs.

Preparing the images
''''''''''''''''''''

Buildroot can be used to generate the necessary images. The defconfig below
uses the release tag ``lf-6.18.37-2.1.0`` for SM, U-Boot, ATF and Linux.

.. code-block:: bash

  $ make qemu_imx95evk_defconfig
  $ make

Afterwards, use the files ``u-boot-spl.bin``, ``m33_rom.bin``, ``m33_image.bin``
and ``sdcard.img`` (already resized to a power of two by Buildroot) to boot the
machine as follows:

Running
'''''''

.. code-block:: bash

  $ qemu-system-aarch64 -machine imx95-evk -smp 7 -m 2G \
      -display none -nodefaults \
      -serial mon:stdio -serial null \
      -drive file=sdcard.img,if=sd,format=raw,bus=1 \
      -device loader,force-raw=on,addr=0x20480000,file=u-boot-spl.bin \
      -device loader,addr=0,file=m33_rom.bin \
      -device loader,addr=0x1FFC0000,file=m33_image.bin \
      -device loader,addr=0x1,cpu-num=6

This shows the Cortex-A55 core booting from SPL to Linux.
To see the SM debug monitor instead, swap the ``-serial`` options, like so:

.. code-block:: bash

  $ qemu-system-aarch64 ... -serial null -serial mon:stdio ...

Briefly, the above command loads the SM, M33 ROM and SPL into the memory. The ROM boots
first on the M33 core at 0x1 and configures the boot information. It then jumps at
0x1FFC0000, which runs the SM firmware. SM then starts the first A55 core from
SPL (0x20480000). SPL then loads the other images from the SD card.

``-smp 7`` is needed because the SoC has 6 A55 cores and one M33 core (which is ``cpu-num=6``).

Limitations
-----------

On a real i.MX95, SPL would be loaded by the ROM. The M33 ROM image that we are
using contains only the output of the ROM (passover and handover information) and
no container parsing, which is why we need to preload it into the RAM (for now)
even if it is already contained in the SD card image.

This ``imx95-evk`` machine does not currently support ELE/V2X.
