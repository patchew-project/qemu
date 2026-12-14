---
name: qemu-issue-helper
description: Fetch and analyze QEMU GitLab issues to formulate reproduction steps, test cases, and code fixes. Trigger when investigating, reproducing, or drafting fixes for QEMU issues.
license: GPL-2.0-or-later
---

# QEMU Issue Helper

Guide the workflow from a GitLab issue report to an actionable reproducer, regression test, and code fix.

## 1. Fetch Issue Data

Use `glab` to fetch the issue description and full discussion thread. Repo: `qemu-project/qemu`.

**Confidential & Security Issues**: Confidential bugs cannot be retrieved via unauthenticated HTTP fetch/scrape tools. Always use `glab` with authenticated session.

### Commands
- **View issue with comments**: `glab issue view <ID_OR_URL> -R qemu-project/qemu --comments`
- **Search issues**: `glab issue list -R qemu-project/qemu --search "<KEYWORDS>"`

**Auth Failures (CRITICAL)**: If `glab` fails with an authentication error (401, expired or invalid token), report directly to the user immediately. Do not attempt scraping or unauthenticated HTTP requests.

## 2. Context Extraction & Discussion Analysis

Extract key information from the issue:
- **Environment**: Host OS, guest architecture, QEMU version/commit.
- **Reproduction CLI**: Minimal QEMU command line, machine type, device options, and arguments.
- **Failure Mode**: Symptom (assertion, crash, memory leak, hang/timeout, incorrect errno or register value).
- **Maintainer & Community Feedback**: Carefully analyze comments. Maintainers often point out why naive fixes are flawed (e.g. connecting a single IRQ to multiple sinks without an IRQ splitter) or cite precedent commits to follow.

### Isolated Worktree for Historical Verification
When verifying historical issues or when instructed to test against an unpatched state:
- Create an isolated worktree checked out at the commit prior to the fix:
  ```bash
  git worktree add /tmp/eval-wt <commit>^ --detach
  ```
- Inspect code and verify behavior against `/tmp/eval-wt` without modifying the active git tree or inspecting subsequent commits.
- Clean up when complete:
  ```bash
  git worktree remove /tmp/eval-wt
  ```

## 3. Test Strategy Selection & Minimal Reproducer

Select the appropriate QEMU test harness:
- **Linux-user syscalls / CPU emulation**: `tests/tcg/multiarch/linux/` or `tests/tcg/<arch>/`. Formulate a small standalone C reproducer.
- **Peripheral MMIO / register / IRQ logic**: `tests/qtest/<device>-test.c`. Formulate a qtest sequence using `qtest_read*` / `qtest_write*` or chardev interactions.
- **Machine boot / board wiring / multi-device**: `tests/functional/` (python test).
- **Core libraries / data structures / QAPI**: `tests/unit/`.

Provide:
1. The minimal standalone reproducer or patch to existing test suites.
2. The expected vs actual behavior when executed against the unpatched tree.

## 4. Code Fix & Patch Hygiene

Draft the fix adhering to QEMU subsystem conventions:
- **QOM Lifecycle**: Ensure symmetry between `instance_init` and `instance_finalize` / unrealize.
- **Resource Management**: Properly close file descriptors on error paths, free timers, and use GLib allocators (`g_autofree`, `g_autoptr`).
- **Error Handling**: Follow `include/qapi/error.h` (use `ERRP_GUARD()`, no trailing newlines/periods in `error_setg()`).

### Commit Trailers & Project Policy
Format the commit message with:
- Clear summary: `<subsystem>: <short description>`
- Explanation of the root cause and the fix mechanism.
- Standard trailers:
  - `Resolves: https://gitlab.com/qemu-project/qemu/-/issues/<ID>`
  - `Reported-by: <Reporter Name> (<@handle>)`
  - `Suggested-by: ...` (if someone suggested the fix approach)
  - `Signed-off-by: ...`
  - `AI-used-for: ...` disclosure per `docs/devel/llm-usage.rst`

**Strict Policy Reminder (`AGENTS.md`)**:
- Never post automated comments or notes to GitLab issues.
- Never open merge requests or push branches to remote repositories.
- Present all findings, reproducers, and patch proposals to the human for review.
