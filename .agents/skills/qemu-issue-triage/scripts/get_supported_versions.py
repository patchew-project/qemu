#!/usr/bin/env python3
#
# QEMU Supported Versions Helper for Issue Triage
#
# Non-destructively fetches origin (assumed mainline) using GitPython,
# inspects origin/master and origin/stable-X branches, and outputs
# the development version, latest stable releases, and triage baseline.
#
# SPDX-License-Identifier: GPL-2.0-or-later

import datetime
import os
import re
import sys
import git

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
QEMU_ROOT = os.path.normpath(os.path.join(SCRIPT_DIR, "..", "..", "..", ".."))


def ordinal(n):
    if 11 <= (n % 100) <= 13:
        return f"{n}th"
    suffix = {1: "st", 2: "nd", 3: "rd"}.get(n % 10, "th")
    return f"{n}{suffix}"


def format_date(dt):
    month = dt.strftime("%b")
    day = ordinal(dt.day)
    year = dt.year
    return f"{month} {day}, {year}"


def get_next_release(dev_ver_str):
    """Predict next release from VERSION file string (e.g. 11.1.50 -> v11.2.0)."""
    m = re.match(r"^(\d+)\.(\d+)\.(\d+)$", dev_ver_str)
    if not m:
        return "next release"
    major, minor, patch = int(m.group(1)), int(m.group(2)), int(m.group(3))
    if patch == 50:
        if minor == 2:
            return f"v{major + 1}.0.0"
        return f"v{major}.{minor + 1}.0"
    return f"v{major}.{minor}.{patch}"


def main():
    try:
        repo = git.Repo(QEMU_ROOT)
    except Exception as e:
        print(f"Error: Unable to open git repository at {QEMU_ROOT}: {e}", file=sys.stderr)
        sys.exit(1)

    # 1. Non-destructive fetch of origin
    if "origin" in [r.name for r in repo.remotes]:
        try:
            repo.remotes.origin.fetch()
        except Exception as e:
            print(f"Warning: Failed to fetch origin: {e}", file=sys.stderr)

    # 2. Development Version from origin/master (or HEAD fallback)
    ref_for_dev = None
    for candidate in ["origin/master", "origin/main", "HEAD"]:
        try:
            ref_for_dev = repo.commit(candidate)
            break
        except Exception:
            continue

    dev_desc = "unknown"
    if ref_for_dev:
        try:
            dev_desc = repo.git.describe(ref_for_dev.hexsha, tags=True, match="v[0-9]*")
        except Exception:
            dev_desc = ref_for_dev.hexsha[:10]

    # Read VERSION file for next release prediction
    version_file = os.path.join(QEMU_ROOT, "VERSION")
    next_rel_hint = ""
    if os.path.isfile(version_file):
        with open(version_file, "r", encoding="utf-8") as f:
            v_content = f.read().strip()
            next_rel = get_next_release(v_content)
            next_rel_hint = f" ({next_rel} will be next release)"

    print(f"Development Version: {dev_desc}{next_rel_hint}")

    # 3. Examine origin branches for origin/stable-X.Y
    stable_branches = []
    if "origin" in [r.name for r in repo.remotes]:
        for ref in repo.remotes.origin.refs:
            m = re.match(r"^origin/stable-(\d+)\.(\d+)$", ref.name)
            if m:
                major, minor = int(m.group(1)), int(m.group(2))
                stable_branches.append(((major, minor), ref))

    stable_branches.sort(key=lambda x: x[0], reverse=True)

    if not stable_branches:
        print("No origin/stable-* branches found.", file=sys.stderr)
        sys.exit(0)

    # Latest stable
    (latest_major, latest_minor), latest_ref = stable_branches[0]
    commit = latest_ref.commit
    dt = datetime.datetime.fromtimestamp(commit.committed_date)
    date_str = format_date(dt)
    short_sha = commit.hexsha[:10]
    try:
        tag = repo.git.describe(commit.hexsha, tags=True, exact_match=True)
    except Exception:
        tag = repo.git.describe(commit.hexsha, tags=True, match="v[0-9]*")

    print(f"Latest Stable: {tag} ({short_sha}, {date_str})")

    # Last few stable versions
    if len(stable_branches) > 1:
        print("Recent Stable Branches:")
        for (major, minor), ref in stable_branches[:4]:
            c = ref.commit
            d = format_date(datetime.datetime.fromtimestamp(c.committed_date))
            sha = c.hexsha[:10]
            try:
                t = repo.git.describe(c.hexsha, tags=True, exact_match=True)
            except Exception:
                t = repo.git.describe(c.hexsha, tags=True, match="v[0-9]*")
            print(f"  - {ref.name}: {t} ({sha}, {d})")

    # Minimum supported version threshold for triage (last two major release series)
    if len(stable_branches) >= 2:
        (min_major, min_minor), _ = stable_branches[1]
        print(f"Supported for Triage: >= v{min_major}.{min_minor}.0 "
              f"(last two release series: {latest_major}.{latest_minor}.x, {min_major}.{min_minor}.x)")


if __name__ == "__main__":
    main()
