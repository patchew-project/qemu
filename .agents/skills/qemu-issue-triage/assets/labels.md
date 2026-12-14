Label | Description
---|---
Accel ➤ HAX | Intel's Hardware Accelerated Execution Manager (HAXM)
Accel ➤ HVF | Apple Hypervisor Framework
Accel ➤ KVM | Linux Kernel-based Virtual Machine
Accel ➤ TCG | QEMU Tiny Code Generator
Accel ➤ WHPX | Microsoft Windows Hypervisor Platform (WHPX)
Accel ➤ Xen | Xen Hypervisor
Audio | Audio devices backends
Audit Tooling::AI | For bugs found with AI / LLM assistance
Audit Tooling::Fuzzer | Issues found via fuzzing. For security issues, please consult https://www.qemu.org/contribute/security-process/
Audit Tooling::Other | Other types of audit tooling including external test suites like LTP, kvm-unit-tests etc.
Audit Tooling::Sanitizer | For issues found using sanitizers such as asan, lsan and tsan
Audit Tooling::Static Analysis | Static analysis such as Coverity or more modern compilers.
Binary ➤ Guest Agent | Issues related to the qemu-guest-agent binary. https://wiki.qemu.org/Features/GuestAgent
Binary ➤ Other | Issue related to a binary without a more specific label
Binary ➤ System Emulator | Issues related to qemu-system-XXXX binaries
Binary ➤ bsd-user | Issues with QEMU's FreeBSD user-mode syscall emulator
Binary ➤ libvfio-user | Issues related to the libvfio-user library
Binary ➤ libvhost-user | The vhost-user library, used by external daemons to provide VirtIO backends to QEMU.
Binary ➤ linux-user | Issues with QEMU's Linux user-mode syscall emulator
Binary ➤ qemu-img | Issues related to the qemu-img command line tool
Binary ➤ qemu-storage-daemon | Issues related to QEMU's storage daemon (https://www.qemu.org/docs/master/tools/qemu-storage-daemon.html)
Bite Sized | Candidates for first contributions; see also https://wiki.qemu.org/Contribute/BiteSizedTasks
Block ➤ 9p | The 9p network file system
Block ➤ CURL | Issues relating to the curl back-end for block devices.
Block ➤ DMG | Apple disk images
Block ➤ FUSE | Problems with presenting block devices via FUSE
Block ➤ NBD | block devices served over the network via qemu-nbd and others
Block ➤ NFS | Issues related to the NFS backend
Block ➤ NVMe | Backend for talking to Non-Volatile Memory Express storage
Block ➤ QCow2 | QEMU's own Copy on Write (v2) block storage backend
Block ➤ SSH | Issues relating to the ssh back-end for block devices
Block ➤ VHDX | The VHDX block driver
Block ➤ VMDK | VMware's Virtual Machine Disk images
CVE::Assigned | A Kind::Security issue that has been assigned a CVE identifier.
CVE::Required | A Kind::Security issue that needs a CVE assignment
Chardev | Character device backends and related issues
Closed::Duplicate | There is already another ticket that is about the same issue
Closed::Fixed | The issue was fixed. Yay!
Closed::Invalid | This issue was not really a problem
Closed::Not Our Bug | This is a bug, but not a bug in QEMU. Please report it and/or include a link to the report.
Closed::Not Reproducible | This issue was not reproducible
Closed::Reporter | Closed by the original reporter for unknown reasons
Closed::Spam | Not actionable due to high volume automated bug filing and/or poor quality AI text and/or scattergun mixing of issues
Closed::Stale | Insufficient response from the reporter to triage questions
Closed::Unbacked Feature | Nobody was willing to work on this feature request
Closed::Wont Fix | The issue was acknowledged, but the fix would be too complex, too expensive, or would introduce other problems.
Cryptography | Issues related to the internal cryptography subsystem
Devel ➤ Build System | configure, make, Meson, ninja, gcc, clang, ccache, etc.
Devel ➤ CI | Continuous Integration; gitlab, patchew, etc.
Devel ➤ GitLab | Issues related to usage of GitLab, without a more specific label
Device ➤ ACPI | Power Management related (ACPI / SMBIOS / HEST / GHES)
Device ➤ Audio | Audio device emulation / virtualization
Device ➤ CXL | Emulation of Compute Express Link, a next generation bus fabric for HPC and NUMA type layouts
Device ➤ FDC | Floppy disk controllers
Device ➤ Graphics | Issues relating to display device emulation, or rendering in general. See also "GUI".
Device ➤ HyperV | For HyperV enlightenments and para-virtualised devices
Device ➤ IDE | Integrated Drive Electronics, the legacy drive interface for PC's and other older systems
Device ➤ IOMMU | IOMMU and SMMU
Device ➤ IVSHM | Inter-VM Shared Memory Device
Device ➤ Input | Keyboards, Mice, Touchscreens, HIDs, etc.
Device ➤ IntC | Issues with emulated and virtualised interrupt controllers (see `hw/intc` although sometimes bits appear under `target/ARCH` especially when hypervisor emulation is involved)
Device ➤ MMIO | mmio and other directly emulated devices
Device ➤ Machine Board | For machine types
Device ➤ NVMe | Emulation of Non-Volatile Memory Express, a modern interface to flash storage
Device ➤ Network | Network device emulation. Use the `Networking` label for backend issues.
Device ➤ Other | Device emulation without a more specific label available
Device ➤ PCI | PCI root bus and device emulation.
Device ➤ PFlash | Parallel NOR flashes emulation
Device ➤ SCSI | Bugs affecting SCSI controllers / endpoints
Device ➤ SDMMC | SD or (e)MMC cards emulation
Device ➤ Serial / Console | Issues related to serial ports / virtual consoles and similar devices
Device ➤ SoC | Devices which are part of a System on Chip (SoC) model rather than a separate component
Device ➤ TPM | Trusted Platform Module (TPM) devices
Device ➤ UFS | Universal Flash Storage (UFS) Controller
Device ➤ USB | Emulation of USB hubs (e.g. ehci, xhci) and devices (e.g. usb-kdb, usb-tablet etc) and USB pass through support
Device ➤ VFIO | Virtual Function IO issues, passing real hardware through to the guest.
Device ➤ VMWare | For VMWare specific enlightenments and para-virtualised devices 
Device ➤ VirtIO | virtio-related issues. https://www.linux-kvm.org/page/Virtio
Device ➤ Watchdog | Devices which reset or reboot the system if not regularly kicked.
Device ➤ i2c | A serial communication bus commonly used to link low speed peripherals on a board (often pronounced "i squared C")
Documentation | Sphinx documentation, man pages, the wiki, --help output, etc.
Emulation ➤ Semihosting | Semihosting calls provide a simple ABI for early bring-up of embedded devices, see https://www.qemu.org/docs/master/about/emulation.html#semihosting
Emulation ➤ Softfloat | QEMU's FPU emulation code (TCG only)
Emulation ➤ icount | issues relating to icount, deterministic execution and record/replay functionality
Firmware ➤ EFI | EFI firmware related issues
Firmware ➤ Other | Issues related to firmware which do not have a more specific "Firmware" label
GUI ➤ Cocoa | Issues related to the Cocoa user interface
GUI ➤ DBus | Issues related to the DBus user interface
GUI ➤ GTK | Issues related to the GTK user interface
GUI ➤ Other | Issues related to graphical user interfaces without a more specific label
GUI ➤ SDL | Issues related to the SDL user interface
GUI ➤ SPICE | Issues related to the SPICE user interface
GUI ➤ VNC | Issues related to the VNC user interface
GuestOS ➤ AIX | Issues related to running AIX guest OS
GuestOS ➤ BSD | Guest OS is BSD (NetBSD/FreeBSD/OpenBSD/etc)
GuestOS ➤ Linux | Guest OS is Linux/Linux-based
GuestOS ➤ OS2 | Issues related to running OS/2 guest OS
GuestOS ➤ Other | A guest OS type without a more specific label available
GuestOS ➤ Windows | Microsoft Windows guest
GuestOS ➤ macOS | Apple macOS / Darwin as  guest OS
HostArch ➤ 32bit | These are mostly TCG related bugs where we sometimes struggle with emulating larger guests, especially atomic and address space issues.
HostArch ➤ AArch64 | Bugs reproducible on AArch64 hosts
HostArch ➤ ARM | Bugs reproducible on ARM hosts
HostArch ➤ LoongArch64 | Bugs reproducible on LoongArch64 hosts.
HostArch ➤ MIPS | Bugs reproducible on MIPS hosts
HostArch ➤ Other | A host architecture issue without a more specific label available.
HostArch ➤ PPC | Bugs reproducible on Power hosts
HostArch ➤ RISCV | Bugs reproducible on RISC-V hosts
HostArch ➤ S390 | Bugs reproducible on s390 hosts
HostArch ➤ Sparc64 | Bugs specific to Sparc64 hosts
HostArch ➤ X86 | Bugs reproducible on x86 hosts
HostOS ➤ BSD | FreeBSD, OpenBSD, NetBSD, and derivatives as host OSes
HostOS ➤ Linux | Linux-based host operating systems (Fedora, RHEL/CentOS, Debian, Ubuntu, openSuSE et al)
HostOS ➤ Other | A host OS issue without a more specific label available
HostOS ➤ Windows | Microsoft Windows host OS
HostOS ➤ macOS | Apple macOS / Darwin as a host OS
Imported ➤ Launchpad | Issues imported from the Launchpad bug tracker
Imported ➤ Security List | Issues imported from the qemu-security mailing list
Interface ➤ CLI | Command Line Interface
Interface ➤ GDB | Issues relating to using GDB via the gdbstub
Interface ➤ Python | Python library issues (./python/)
Interface ➤ QAPI/QMP | QEMU API / QEMU Machine Protocol, HMP and CLI, etc.
Interface ➤ QOM | QEMU Object Model
Interface ➤ TCG plugins | Anything related to the TCG plugins feature
Kind::Bug | Bug or defect in functionality.
Kind::Feature Request | Feature request or new functionality.
Kind::Question | A question or query about QEMU. May be better asked via https://www.qemu.org/support/
Kind::Security | This is a security issue - see https://www.qemu.org/docs/master/system/security.html for guidance
Kind::Task | Research, investigations, and miscellaneous issues.
Migration | For issues with machine serialisation (savevm, loadvm) and migration.
Networking | Networking backends
Regression | This is a regression from previously working behaviour
Stable::To Backport | The bug was reported on a stable branch and needs to be backported on the next release from the branch
Stable::can't fix | The bug was reported on a stable branch but the fix is too invasive for backporting
Stable::obsolete | The bug was reported on a stable branch that is not maintained anymore
Storage | Block subsystem, Storage devices, etc.
Sysadmin | Issues related to QEMU project infrastructure. You should probably also check on the projects IRC channel if the issue is urgent - https://www.qemu.org/support/
Target ➤ ARM | Arm AArch32 or AArch64 [arm, aarch64]
Target ➤ AVR | Atmel AVR [avr]
Target ➤ Alpha | DEC Alpha [alpha]
Target ➤ HPPA | Hewlett-Packard Precision Architecture; HP/HP, PA-RISC [hppa]
Target ➤ Hexagon | Qualcomm Hexagon [hexagon]
Target ➤ LoongArch64 | loongarch64 target architecture
Target ➤ M68k | Motorola 68000 [m68k]
Target ➤ MIPS | MIPS [mips, mipsel, mips64, mips64el]
Target ➤ MicroBlaze | Xilinx MicroBlaze [microblaze, microblazeel]
Target ➤ Nios2 | Altera Nios II [nios2]
Target ➤ OpenRISC | OpenRISC [or1k]
Target ➤ PPC | IBM Power Architecture, PowerPC [ppc, ppc64, ppc64le]
Target ➤ RISC-V | RISC-V [riscv32, riscv64]
Target ➤ RX | Renesas RX [rx]
Target ➤ S390x | IBM Z, SystemZ, zSeries [s390x]
Target ➤ Sparc | Sun Microsystems SPARC [sparc, sparc64]
Target ➤ TriCore | Infineon TriCore [tricore]
Target ➤ X86 | Intel/AMD x86 [i386, x86_64]
Target ➤ Xtensa | Tensilica Xtensa [xtensa, xtensaeb]
Target ➤ sh4 | Renesas SuperH [sh4, sh4eb]
TestCase | The report includes a testcase
Tests ➤ Block | Issues related to block I/O tests (tests/qemu-iotests/)
Tests ➤ Flaky | For test cases that are flaky when run locally or under CI
Tests ➤ Functional | Issues related to functional tests (tests/functional/)
Tests ➤ Other | Test related which does not have a more specific label available See https://www.qemu.org/docs/master/devel/testing/index.html
Tests ➤ QTest | Issues related to qtests (tests/qtests/)
Tests ➤ Unit | Issues related to unit tests (tests/unit/)
Workflow::Confirmed | Bugs that have been confirmed and reproduced.
Workflow::In Progress | Someone is working on this issue.
Workflow::Needs Info | Issue has insufficient information to verify.
Workflow::Patch Available | A patch is available
Workflow::Triaged | Issue has been triaged and given a topic label.
ppc64-powernv | 
ppc64-pseries | 
