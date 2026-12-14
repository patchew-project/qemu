---
name: qemu-code-reviewer
description: Review QEMU patches, commits, and diffs for code smells, resource leaks, QOM conventions, error handling rules, and style compliance.
license: GPL-2.0-or-later
---

# QEMU Code Reviewer Skill

Provide structured review of QEMU patches, commits, and diffs. Review inline
without applying patches to the active working tree. The agent serves as an
assistant to human reviewers, identifying potential defects and style issues
for human consideration.

## Inline Review Workflow

1. **Inspect Commit or Diff**:
   - For a mailing list series by Message-ID:
     Obtain the patch series (without discussion replies) into a temporary directory using `b4 am`:
     ```bash
     b4 am -o <tempdir> <message-id>
     ```
     This creates `<tempdir>/*.mbx` (patches prepared for `git am`) and `<tempdir>/*.cover` without modifying the active git branch or working tree. Inspect the `.mbx` file directly in place. Clean up `<tempdir>` when finished.
   - For an existing commit: `git show <commit-hash>`
   - For a local patch/mbox: inspect the text directly or check cleanly with `git apply --check <patch>`
   - For staged/unstaged changes: `git diff` or `git diff --cached`
2. **Style Check**:
   - Run `scripts/checkpatch.pl` on the commit, patch, or `.mbx` file:
     ```bash
     ./scripts/checkpatch.pl <commit-hash>^..
     # or on an mbox:
     ./scripts/checkpatch.pl <tempdir>/*.mbx
     ```
3. **Analyze Code Smells & Architectural Conventions** (see heuristics below).
4. **Report Findings**:
   - Organize findings by severity: Potential Bugs / Resource Leaks, Architectural / QOM Conventions, Style / Minor.
   - For clean commits, confirm clean review with no false positives.

---

## QEMU Review Heuristics & Code Smells

### 1. Resource Management & Leaks
- **Leaked File Descriptors**: When retrieving a file descriptor (e.g. from monitor or `open()`), ensure every error path calls `close(fd)` before returning.
- **QOM Lifecycle Symmetry**: Resources allocated in `instance_init` (e.g., timers created with `timer_new_ns()`) must be freed in `instance_finalize` (e.g., `timer_free()`). Otherwise, object destruction and device introspection tests (`device-introspect-test`) leak memory under AddressSanitizer.
- **Dynamic List Cleanup**: When accumulating items into a `GSList` or `GList`, ensure the list is freed (`g_slist_free()`, `g_autoptr`) on all return paths, including normal/success return.
- **GLib Allocation Conventions**: Use GLib routines (`g_new()`, `g_malloc()`, `g_free()`) rather than raw libc `malloc()` / `free()`. Prefer `g_autofree` / `g_autoptr` to prevent leaks on early error exits.
- **Superfluous `g_strdup`**: Avoid allocating memory when passing string constants to APIs taking `const char *`.

### 2. Error Handling (`include/qapi/error.h`)
- **`ERRP_GUARD()`**: Any function taking `Error **errp` that dereferences `*errp`, tests `if (*errp)`, or calls `error_prepend(errp, ...)` must use `ERRP_GUARD()` at the start of the function.
- **`error_setg()` formatting**: Error messages must not end with a period (`.`) or newline (`\n`).
- **No Abort in Runtime Guest Paths**: Functions handling guest requests, configuration, or hotplug should report errors via `Error **errp` rather than calling `exit()`, `abort()`, or passing `&error_fatal` / `&error_abort`.
- **Return Convention**: Recommend that functions returning error information via `Error **errp` also return a `bool` (true on success, false on failure) or pointer (NULL on failure) rather than `void`.

### 3. QOM & Device Emulation
- **`instance_init` vs `realize`**: `instance_init` must never fail or allocate guest-visible resources. Connecting IRQs, mapping MMIO, or interacting with backends belongs in `realize`.
- **MemoryRegionOps Access Sizing**: If `valid.min_access_size = 1` allows sub-word accesses, calculating register indices as `offset >> 2` without checking `offset` alignment or handling sub-word offsets causes aliasing or incorrect register access.
- **Device Endianness**: Avoid `DEVICE_NATIVE_ENDIAN` in architecture-specific or bus peripherals that have defined endianness (use `DEVICE_LITTLE_ENDIAN` or `DEVICE_BIG_ENDIAN`).

### 4. Concurrency & Locking
- **Lock Guards**: Prefer `QEMU_LOCK_GUARD` or `WITH_QEMU_LOCK_GUARD` over manual `qemu_mutex_lock()` and `qemu_mutex_unlock()` pairs across multiple `return` or `goto` branches to prevent deadlocks on early exits.

### 5. Patch Hygiene & Splitting
- **Subject & Subsystem Tag**: Check that commit messages have an accurate subsystem prefix (`hw/arm:`, `migration:`, `linux-user:`).
- **Trailers**: Look for standard tags: `Signed-off-by:`, `Fixes:`, `Resolves:` (for GitLab issues), `Cc: qemu-stable@nongnu.org`.
- **Two-Commit Rule for New Devices**: When adding a new device to an existing board, separate the changes into two commits: (1) add device model, (2) wire device into the machine/board.
- **Accompanying Tests**: Bug fixes and new emulation features should include or update tests (`tests/qtest`, `tests/functional`, or `tests/tcg`).
