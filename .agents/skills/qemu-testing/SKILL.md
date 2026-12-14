---
name: qemu-testing
description: Find, list, and run QEMU tests (Unit, QTest, Functional, TCG). Trigger when user asks about tests or you need to lists available tests or run them. Includes sub-agent spawning.
license: GPL-2.0-or-later
---

# Instructions
Need recent QEMU build before testing. See `qemu-build` skill.
Official testing docs: `docs/devel/testing/` (specifically `main.rst`).

## Test Suite Classification Guide

All tests can be accessed via the meson test runner. Invoke `meson` with the `run` script in the build dir:

`$BLD/run meson test [--suite suite] [testname]`

Avoid running invalid/incompatible tests. Know the suites:

### 1. QTest (`./run meson test --suite qtest`)
- **Scope**: **System Emulation Only** (needs `qemu-system-*` binary).
- **Nature**: Exercises virtual devices, registers, buses, boards. Host-side test communicating with guest over custom protocol. No real guest OS/BIOS booted.
- **When to run**: Modifying virtual devices (`hw/`), PCI/USB/ISA buses, interrupt controllers (`intc/`), machine/board definitions.

### 2. Functional Tests (`./run meson --suite func-quick` and `./run meson --suite func-thorough`)
- **Scope**: **System Emulation Only** (needs system binary).
- **Nature**: Python system integration tests. Boots real guest kernels, tests OS images, migration, end-to-end setups.
- **When to run**: Validating board features, system-level CPU features, full machine boot.
- **Individual**: The `func-thorough` suite can take a long time to run, save time by running individual tests

### 3. TCG Tests (`./run meson --suite tcg`)
- **Scope**: **Mostly User Mode** (needs guest user-space translation, e.g., `qemu-aarch64`), some system tests.
- **Nature**: Compiles/runs real guest programs (e.g. SVE vector math, float tests) inside emulated CPU. Verifies translation, GDB stub, plugins.
- **When to run**: Modifying CPU ISA translation (`target/`), emulation helpers (`target/*/tcg/`), software float (`fpu/`), TCG JIT compiler (`tcg/`).

### 4. Unit Tests (`./run meson test --suite [block|decodetree|unit|softfloat|tracetool]`)
- **Scope**: **Independent/Global** (architecture/target agnostic).
- **Nature**: Standalone C unit tests for core parts (glib, QDict/QList, crypto, standalone float math, block, ).
- **When to run**: Modifying core utilities (`util/`), data formats (`qobject/`), crypto (`crypto/`), or floating-point math (`fpu/`).

## Launch Tests via Sub-Agent
**CRITICAL**: NEVER run tests in main agent context. ALWAYS spawn sub-agent.
Pass build/test commands and build directory in sub-agent `task` argument. Direct sub-agent what to verify and report.
Example: `task: "Go to builds/debug, run meson tests touching replay, report results."` or `task: "Run the tcg tests in builds/arm, summarize fails."`

### Meson from Build Directory
Use build `run` script for correct meson version:
- **Example**: `$BLD/run meson test --suite thorough --list` (lists thorough suite tests).

## Run Individual Tests

### Functional Tests
Run individual tests from source dir:
- **Example**: `env QEMU_TEST_QEMU_BINARY=$BLD/qemu-system-aarch64 $BLD/run tests/functional/aarch64/test_virt_vbsa.py`

### TCG Tests
Run single test for specific target from build dir:
- **Example**: `./qemu-aarch64 ./tests/tcg/aarch64-linux-user-linux-madvise.test`

However running with meson will ensure the correct wrapper scripts and/or command line options.
- **Example**: `./run meson test x86_64-linux-user-plugin-setpc-with-test-plugin-set-pc`

### Env Variables
- `V=1`: Verbose test output.
- `SPEED=slow`: Run slow tests normally skipped.

## Report Results
**CRITICAL**: Summarize results to caller.
1. **Summary**: Success or failure.
2. **Failures**: Excerpt exact logs (compiler errors, test fails).
3. **Full Paths**: Provide **absolute file paths** to logs/results for inspection.
