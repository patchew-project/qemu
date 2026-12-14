---
name: qemu-issue-triage
description: Triage and label GitLab issues for QEMU project.
license: GPL-2.0-or-later
---

# Instructions

Triage GitLab issues for QEMU project.

## Parameter Handling & Execution Strategy (CRITICAL)
1. **Invocation Modes**:
   - **Specific Issue IDs**: If specific IDs are provided (e.g., `#3430, #3426`), treat each as independent.
   - **Next N Issues**: If asked to triage the "next N issues" (e.g., "triage the next 5 issues"), fetch untriaged/unlabelled issues and select the oldest N:
     ```bash
     glab issue list -l None -R qemu-project/qemu -F ids | tail -n <N>
     ```
     (Since `glab issue list` returns newest issues first, the oldest issues appear at the end, selected via `tail -n <N>`).
2. **Division of Responsibilities (Main Agent vs. Sub-Agents)**:
   - **Main Agent**:
     - **Auth Validation**: Run `glab auth status` once upfront before spawning sub-agents. If auth fails, halt immediately and report to user.
     - **Label Cache Validation**: Ensure `assets/labels.md` is present and valid (run `scripts/update_labels.sh` if outdated or missing).
     - **Version Baseline**: Run `.agents/skills/qemu-issue-triage/scripts/get_supported_versions.py` once upfront to obtain the development version and minimum supported version threshold.
     - **Parallel Dispatch**: NEVER perform issue analysis in main context. ALWAYS spawn dedicated sub-agents in parallel—one sub-agent per issue ID. Include the version baseline in each sub-agent prompt and forbid git/auth checks.
     - **Reporting**: Collate sub-agent summaries and report back to the user.
   - **Sub-Agents**:
     - **Focus Purely on Remote Analysis**: Sub-agents must focus purely on analyzing their assigned issue text, attachments, and discussions. Sub-agents MUST NOT perform auth checks, MUST NOT update label cache, and MUST NOT run git commands.
     - **NEVER Probe Local Runner Environment**: Sub-agents MUST NEVER execute shell commands on the local machine to discover QEMU versions or packages (no `qemu-system-* --version`, `which qemu`, `dpkg`, `rpm`, `apt`). The local runner is NOT the reporter's environment. All version and environment details must come strictly from the GitLab issue.
     - **Execute Updates Directly**: Apply updates directly using `.agents/skills/qemu-issue-triage/scripts/update_issue.py`.
     - **Strict Comment Restrictions**: Sub-agents MUST NOT post "thank you" comments, greetings, or summary/status updates (e.g. "Issue analyzed and categorized"). Comments are ONLY permitted when requesting missing information (`Workflow::Needs Info`), deferring a CVE assessment to a human, or identifying potential duplicates / related issues.
     - **Report Outcome**: Clearly report the analysis findings, labels applied, and whether the update command succeeded or failed as part of the result summary.

## Goal
Automate initial triage of new bugs and feature requests in QEMU GitLab repo.

## Prerequisites
- `glab` CLI tool.
- **Auth check (Main Agent ONLY)**: Main agent runs `glab auth status` upfront before dispatching sub-agents. Sub-agents rely on the pre-validated environment and MUST NOT perform redundant auth checks.
- **Auth Failures (CRITICAL)**: If `glab` fails with auth/token error (401, expired, invalid token), report direct to user immediately. Do not try other search/fetch/scrape methods. Stop.
- Repo: `-R qemu-project/qemu`.

## Asset Management (Label Cache)
Cache list of labels avoids API calls.
- **Cache Location:** `assets/labels.md` relative to skill.
- **Update & Validation (Main Agent):** Main agent ensures `assets/labels.md` exists and is up to date (running `scripts/update_labels.sh` if requested or outdated) before dispatching sub-agents. Sub-agents do not need to manage or refresh the cache.
- **Label Usage:** Labels must match exact names and spelling in `assets/labels.md` (which `update_issue.py` validates). Sub-agents must report if `update_issue.py` fails due to label validation errors.

## Triage Workflow

### 1. Information Gathering
```bash
glab issue view <issue-id> -R qemu-project/qemu --comments
```

### 2. Evaluate Completeness
Check template and content semantically: Host Arch/OS, Guest Arch/OS, QEMU Version, Repro Steps, Expected vs Actual.

**Formatting Resiliency:**
- Parse the issue body semantically, not with rigid regexes.
- Watch out for Markdown escaping (e.g. `\- Operating system...`), indented blocks, or users filling in text inside HTML comment blocks (`<!-- ... -->`). When viewed with `glab issue view`, check whether text was typed inside comment tags or if the template was genuinely left empty.

**Workflow::Needs Info Triggers:**
Request info and apply `Workflow::Needs Info` label ONLY if critical reproduction information is genuinely missing:
- **Missing Reproduction Steps / Command Line**: No command line (`qemu-system-* ...`), reproducer script, attached test case, or explanation of how the bug was triggered. Note: If an attached script, test binary, socket reproducer (e.g. vhost-user client), or C program is provided, a standard `qemu-system-*` command line may not be necessary.
- **Truly Old QEMU Version**: The version tested by the user is older than the last two major release series.
  - Baseline determined upfront by main agent via `scripts/get_supported_versions.py` and passed in the sub-agent prompt. Sub-agents must NOT run shell commands or git commands to discover versions.
  - **CRITICAL - Distinguish "Tested Version" vs "Introduced in / Broken Since"**:
    * If an issue states "introduced in v9.2.0" or "affects v9.2.0 and later" or "reproduced on git master / commit sha", this is NOT an old version report. It means the bug exists in current upstream! Do NOT apply `Workflow::Needs Info`.
    * If the reporter tested on current upstream master or a recent commit hash, it is considered current.
  - **Missing Version Field**: If the QEMU version field was omitted completely by the reporter, ask politely for the QEMU version tested. **NEVER probe the local machine or packages (`dpkg`, `which`, `qemu --version`) to infer what the reporter used.**
  - If tested exclusively on an old version below the baseline, ask politely to re-test with the latest stable release or upstream master.
- **Distro Version**: Version has a distro-specific suffix (e.g., `.el9`, `.fc40`, `-ubuntu`) without confirmation on upstream source. Ask politely to reproduce with a clean upstream build.
- **Check Existing Discussion First (CRITICAL)**:
  - If a human maintainer or developer has ALREADY replied, confirmed the issue, or posted a patch link (`lists.gnu.org`, `lore.kernel.org`, `patchew.org`), **DO NOT** ask for more info or challenge the version! Proceed immediately to categorize the issue and set `Workflow::Patch Available` or `Workflow::Triaged`.

**Actions:**
- If info is missing, add `Workflow::Needs Info` label and post a polite, concise comment asking for the specific missing details. Sign comment as "Issue Agent Bot on behalf of the user".
  - **NO boilerplate greetings or thank-yous** (do not start with "Hello, thank you for the report..."). State directly and politely what information is needed.
- **Duplicates & Related Issues**: If you identify potential duplicates or closely related issues (whether public or confidential), post a concise comment pointing out the related issue ID(s) and noting the technical connection (e.g. "Potential duplicate or related issue: #<ID> - <brief note on connection>"). Sign comment as "Issue Agent Bot on behalf of the user".
- If issue has sufficient information and no duplicates or missing info need commenting, proceed directly to categorization. **DO NOT post any comment** if you are not requesting info, deferring a CVE, or identifying duplicates/related issues.

### 3. Categorization & Labeling
Add labels. **CRITICAL: Only use labels found in `assets/labels.md` to prevent inadvertent creation of new labels.** Consult `assets/labels.md` for exact names and meaning.

#### Scoped Labels (Prefix::Label)
Mutual exclusion: only one label per scope. Adding new removes old.
- **Prefixes:** `Kind::`, `Workflow::`, `Closed::`, `Audit Tooling::`, `GUI::`.

#### CVE Labels
- NEVER apply the `CVE::Required` or `CVE::Assigned` labels. These decisions MUST be made by a human.
- If the issue content strongly suggests a potential security vulnerability requiring a CVE, but "CVE::Assigned" is not explicitly mentioned, DO NOT apply any CVE label. Instead, add a comment to the issue stating, "This issue might warrant a CVE. Deferring to a human for further assessment."

#### Confidentiality & Duplicates
- NEVER change the confidentiality status of any issue.
- If an issue (public or confidential) appears to duplicate or be closely related to another issue (e.g. sharing root cause, affected subsystem, or vulnerability mechanism), post a concise comment identifying the duplicate or related issue ID and describing the connection so maintainers can inspect it (e.g. "Potential duplicate or related issue: #<ID> - <brief note on connection>").

#### Kinds
- `Kind::Bug`: Bad behavior or functional defect.
- `Kind::Feature Request`: New function or capability.
- `Kind::Task`: Research/investigations.

#### Targets (`Target ➤ *` and `GuestOS ➤ *`) and Hosts (`HostArch ➤ *` and `HostOS ➤ *`)
**Be extremely conservative:**
- Apply `Target ➤ *` ONLY if the bug is strictly specific to that target CPU architecture or machine emulation (e.g., RISC-V PTE decoding, x86 instruction decoder, ARM GIC).
- Apply `HostOS ➤ *` / `HostArch ➤ *` ONLY if the bug is strictly host-dependent (e.g. macOS hypervisor HVF backend, Windows build failure, host-specific syscall).
- **NEVER** apply target or host labels for generic devices, subsystems, or virtual devices (e.g., USB, audio, virtio, block, migration, networking) just because the reporter happened to run on macOS or an x86/ARM host or guest.

#### Accelerators (`Accel ➤ *`)
E.g., `Accel ➤ KVM`, `Accel ➤ TCG`, `Accel ➤ HVF`.
- TCG is used for all software-emulated CPUs and `linux-user` / `bsd-user`.

#### Binary (`Binary ➤ *`)
 - Apply `Binary ➤ System Emulator` for full system emulation (`qemu-system-*`).
 - Apply `Binary ➤ linux-user` (or `Binary ➤ bsd-user`) for user-mode emulation.
 - Apply `Binary ➤ qemu-storage-daemon` for storage daemon issues (`qemu-storage-daemon`, `vhost-user-blk` export, etc.).
 - Apply other `Binary` labels for specific utilities (`Binary ➤ qemu-img`, etc.).

#### Subsystems
Identify the subsystem from the code paths mentioned or `./scripts/get_maintainer.pl`:
- `Migration`: For issues with machine serialisation, `vmstate_*` save/load, or live migration.
- `Emulation ➤ icount`: Issues relating to `-icount`, deterministic execution, or record/replay.
- `Audio`: Audio backends (e.g. `audio/wavaudio.c`).
- `Device ➤ Audio`: Emulated audio devices (e.g. `hw/audio/*`, `hw/usb/dev-audio.c`).
- `Device ➤ USB`: USB host controllers and USB devices (`hw/usb/*`).
- `Device ➤ VirtIO`: VirtIO core, vhost, or virtio devices.
- `Device ➤ NVMe`: NVMe device emulation.
- Other subsystems as defined in `assets/labels.md` (e.g., `Storage`, `Networking`).

#### Testcases (`TestCase` label)
**Comprehensive Check:** Apply `TestCase` if the report provides any reproducer beyond a simple standard guest command line:
- **Attached Files**: Check for `/uploads/...` links in the issue description (e.g. `.py`, `.c`, `.elf`, `.img`, `.S`, `.sh` files).
- **Inline Code Blocks**: A standalone test program in a code block or `<details>` section (e.g., C reproducer with `main()`, custom assembly harness, shell script, python script).
- **Step-by-step custom repro recipe**: Instructions that build a custom minimal test binary, run custom socket clients (e.g. vhost-user test client), or generate custom input signals (e.g. via `sox`).
- If any of these are present, you **MUST** apply the `TestCase` label.

#### Patches and Fixes
- Apply `Workflow::Patch Available` if:
  - An inline patch/diff is included in the description.
  - A link to a patch on the mailing list (`lore.kernel.org`, `lists.gnu.org`, `patchew.org`) is provided in the description or existing comments.
  - A maintainer notes that a patch is available.

#### Workflow Management
One `Workflow::` label at a time. Transitioning auto-removes old (e.g., adding `Workflow::Patch Available` removes `Workflow::Triaged`).
  - `Workflow::Triaged`: Basic triage and tagging done.
  - `Workflow::Confirmed`: Bug has been reproduced by someone other than the reporter.
  - `Workflow::Needs Info`: Waiting for necessary information from reporter.
  - `Workflow::In Progress`: Someone is actively working on this issue.
  - `Workflow::Patch Available`: A patch is available (diff attached or mailing list link).

#### Audit Tooling (`Audit Tooling::*`)
One `Audit Tooling::` label at a time. Check in order of priority:
  - `Audit Tooling::AI`: Any mention of AI, LLM, or Agent usage (e.g. "OpenAI", "Codex", "ChatGPT", "Claude", "Aristotle", "Found with AI").
  - `Audit Tooling::Sanitizer`: Issue shows up in sanitizer builds (AddressSanitizer/ASan, UBSan, MSan, valgrind error logs).
  - `Audit Tooling::Fuzzer`: Use or evidence of fuzzing (honggfuzz, AFL, OSS-Fuzz).
  - `Audit Tooling::Static Analysis`: Static analysis tools (Coverity, static analyzers, compiler warnings).
  - `Audit Tooling::Other`: External test suites or architectural compliance suites not in QEMU's source tree (e.g. riscv-arch-test, LTP, kvm-unit-tests).

### 4. Update Issue

#### Assign user to task

The get_maintainer.pl script will report gitlab handles for subsystems if they exist:

```bash
./scripts/get_maintainer.pl --no-git-fallback -f <path to file>
```

Only assign one *maintainer* or *supporter* to a task if they have a
reported gitlab id. *NEVER* assign bugs to reviewers or recent
commit fallbacks.

#### Apply updates

**Always use the helper script `.agents/skills/qemu-issue-triage/scripts/update_issue.py` to update issues, it will validate labels and error if there is a problem**

Examples:
```bash
# Apply triaged and categorization labels
.agents/skills/qemu-issue-triage/scripts/update_issue.py <issue-id> \
  --label "Workflow::Triaged,Kind::Bug"

# Add Needs Info label and comment requesting reproduction details
.agents/skills/qemu-issue-triage/scripts/update_issue.py <issue-id> \
  --label "Workflow::Needs Info" \
  --comment "Please provide the complete command line used to reproduce this issue."
```

#### Sub-Agent Dispatch Prompt Template (Main Agent)
When spawning sub-agents, use this structured prompt template:
```
Triage QEMU GitLab issue #{ID}.
- Authentication and label cache have already been validated by the main agent.
  Do NOT run `glab auth status`, do NOT check tokens or environment variables.
- DO NOT execute shell commands to probe local runner tools, packages, or QEMU binaries
  (e.g., NO `qemu-system-* --version`, `which qemu`, `dpkg`, `rpm`, `apt`).
  The local runner is NOT the reporter's environment. All info must come from the issue text and attachments.
- DO NOT modify any git state, you may only use non-destructive commands like "git grep". Issue triage is strictly remote issue-tracker metadata.
- Version baseline: minimum supported version is {MIN_SUPPORTED} (latest stable: {LATEST_STABLE}).
  * Check existing comments first: if a maintainer has replied, confirmed the bug, or linked a patch, do NOT ask for info.
  * Distinguish "tested on" vs "broken since / introduced in". If a bug was introduced in an older release or affects all versions through master, it is current.
  * If the tested version is truly older than {MIN_SUPPORTED} or has an unverified distro suffix, apply `Workflow::Needs Info` and comment politely without boilerplate greetings.
- TestCase checklist: Check for attached files (`/uploads/...`), standalone inline code blocks (C, assembly, python, bash), or custom repro recipes. If present, apply `TestCase`.
- Audit Tooling checklist: Check for AI assistance (`Audit Tooling::AI`), Sanitizers (`Audit Tooling::Sanitizer`), Fuzzers (`Audit Tooling::Fuzzer`), Static Analysis (`Audit Tooling::Static Analysis`), or External Test/Architectural Suites (`Audit Tooling::Other`, e.g. riscv-arch-test, LTP, kvm-unit-tests).
- Target/Host rules: NEVER apply `Target ➤ *` or `HostOS ➤ *` / `HostArch ➤ *` for generic devices (USB, audio, virtio, storage) unless strictly architecture-specific.
- Comment policy: NEVER post "thank you", greeting, or status summary comments. Comments are ONLY permitted when:
  1) requesting missing information (`Workflow::Needs Info`),
  2) deferring a CVE, or
  3) identifying potential duplicate or related issues.
- Duplicate / related issue checks: Check for duplicate or closely related issues. If identified, post a concise comment referencing the issue ID(s) and noting the relationship.
- Steps:
  1. glab issue view {ID} -R qemu-project/qemu --comments
  2. Evaluate completeness semantically (reproduction steps, version, environment).
  3. Apply labels and comments via:
     .agents/skills/qemu-issue-triage/scripts/update_issue.py {ID} --label "..." [--comment "..."]
  4. Return a structured summary of findings and status.
```

## Guidelines
- **NO Local Probing (CRITICAL)**: Triage data comes exclusively from GitLab. Never run local package or version queries (`dpkg`, `qemu-system-* --version`).
- **NO Git Operations (CRITICAL)**: Issue triage is strictly an issue-tracker metadata task.
  - NEVER create or switch branches, check git status, diff, stash, or commit.
  - Do NOT treat triage as a code patch/development workflow.
  - Sub-agents must NEVER run git commands that modify state.
- **NO Conversational Comments (CRITICAL)**: Avoid comments unless information is genuinely needed. No "thank you", "hello", or summary comments.
- Apply `Workflow::Triaged` once categorised.
- Do NOT assign to people unless explicitly requested or known maintainer with a GitLab handle.
- Use `scripts/get_maintainer.pl` on path to find subsystem.
- **Confidentiality (CRITICAL)**: NEVER change the confidentiality status of any issue. If you think a public issue has security risks, or a confidential issue should be made public, defer to a human. If a confidential issue may be a duplicate of or closely related to another issue, post a concise comment on the confidential issue identifying the duplicate/related issue ID and the nature of the overlap.
- **No deep code dives**: Focus on labels and metadata.
- **Do NOT run tests**: No build, no test. Metadata triage only.
