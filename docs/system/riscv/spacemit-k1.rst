.. SPDX-License-Identifier: GPL-2.0-or-later

SpacemiT MusePi Pro board (``musepi-pro``)
==========================================

The ``musepi-pro`` machine models the Linux-visible subset of the SpacemiT K1
SoC used on the MusePi Pro board.  It provides eight generic RV64 harts in two
clusters of four.  It does not model the X60-specific ISA extensions or the
board's complete peripheral set.

Supported devices
-----------------

The current model provides:

* Eight generic RV64 harts in a fixed 1-socket, 2-cluster, 4-core topology;
* 8 GiB of RAM by default, or 16 GiB with ``-m 16G``; the first 2 GiB starts
  at ``0x0`` and the remaining RAM starts at ``0x100000000``;
* 256 KiB of on-chip SRAM at ``0xc0800000`` for the reset vector;
* A SiFive-compatible PLIC at ``0xe0000000`` with 159 interrupt sources;
* An ACLINT software interrupt and machine timer block at ``0xe4000000`` with
  a 24 MHz timebase; and
* The 32-bit-access 8250-compatible UART0 at ``0xd4017000`` on interrupt 42.

The model expects a QEMU-specific MusePi Pro device tree describing the
modeled devices.  QEMU validates the CPU, PLIC, CLINT and UART descriptions,
updates the CPU ISA properties to match its CPU model, and sets the memory
node to match the selected RAM size.  UART0 is described as ``ns16550a``
with a 1.8432 MHz clock, matching the QEMU UART baud base.

Boot options
------------

Firmware and Linux boot require an external QEMU-specific MusePi Pro DTB.
The DTB must describe the eight K1 harts and the PLIC, CLINT, and UART0 at the
addresses listed above.  The default RAM size and eight-hart topology should
be used; the only supported RAM override is ``-m 16G``.

.. code-block:: bash

   $ qemu-system-riscv64 \
       -machine musepi-pro \
       -bios /path/to/opensbi-fw.bin \
       -kernel /path/to/Image \
       -initrd /path/to/initramfs.cpio \
       -dtb /path/to/k1-musepi-pro-qemu.dtb \
       -append "console=ttyS0,115200 earlycon=uart8250,mmio32,0xd4017000,115200" \
       -nographic

When using OpenSBI ``fw_dynamic.bin``, provide a next-stage image with
``-kernel``.  Without one, the next-stage entry address is zero, inside the
M-mode firmware region, and OpenSBI rejects the handoff.

The model starts firmware at the low RAM bank and places the reset vector in
SRAM.  The current `OpenSBI generic defconfig
<https://github.com/riscv-software-src/opensbi/blob/master/platform/generic/configs/defconfig>`_
enables both the K1 and K3 platform overrides.  The K1 override matches the
DTB's ``spacemit,k1`` compatible and accesses K1-specific CSRs, CCI registers,
and cluster boot-vector registers.  The `SpacemiT HSM driver
<https://github.com/riscv-software-src/opensbi/blob/master/lib/utils/hsm/fdt_hsm_spacemit.c>`_
also accesses private CPU wake and idle registers.  This machine does not
implement those interfaces.

For this QEMU model, build generic OpenSBI with
``PLATFORM_SPACEMIT_K1``, ``PLATFORM_SPACEMIT_K3``, and
``FDT_HSM_SPACEMIT`` disabled.  This leaves OpenSBI's generic hart-start path
to use IPIs for harts already running in firmware.  This path has booted
Linux 7.3.7 with eight harts and a serial console on ``musepi-pro``.

An alternative tested firmware is built from the SpacemiT OpenSBI K1 branch
at commit ``fe3b1fbb9a216d23a70988ee516ee60771417a7e`` using a generic
configuration.  That source also needs QEMU-specific guards around private
CSR and cache operations in common code; disabling the platform options
alone is insufficient.  The guarded firmware is intended for this QEMU
model and has booted Linux with eight harts and an interactive serial shell.

Limitations
-----------

This is an early model intended for platform and firmware development.  It
does not model the K1 boot ROM, DDR training, private CPU extensions, cluster
wake-up registers, K1 clock and reset controllers, or peripherals beyond
PLIC, CLINT/ACLINT, UART0, RAM, and SRAM.  The generic OpenSBI configuration
described above is required for this boot path.
