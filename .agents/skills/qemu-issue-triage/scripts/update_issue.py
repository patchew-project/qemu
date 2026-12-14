#!/usr/bin/env python3
#
# QEMU GitLab Issue Triage Update Helper
#
# Minimal helper script to update GitLab issue labels and post triage comments
# with QEMU project defaults, direct API label validation, and authentication
# checks.
#
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import os
import sys
import difflib

import gitlab
import gitlab.exceptions

PROJECT_PATH = "qemu-project/qemu"
GITLAB_URL = "https://gitlab.com"
BOT_SIGNATURE = "Issue Agent Bot on behalf of the user"

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


def get_labels_cache_path():
    """Return path to assets/labels.md relative to script."""
    return os.path.normpath(os.path.join(SCRIPT_DIR, "..", "assets",
                                         "labels.md"))


def get_update_labels_script_path():
    """Return path to update_labels.sh relative to script."""
    return os.path.normpath(os.path.join(SCRIPT_DIR, "update_labels.sh"))


def parse_labels(label_args):
    """Normalize repeatable or comma-separated label arguments into a list."""
    labels = []
    if isinstance(label_args, str):
        label_args = [label_args]
    for arg in label_args:
        for part in arg.split(","):
            part = part.strip()
            if part and part not in labels:
                labels.append(part)
    return labels


def authenticate_gitlab(token):
    """Authenticate with GitLab API or exit cleanly with error message."""
    if not token:
        print("No GitLab authentication token found, "
              "Set GITLAB_TOKEN env var or pass via --token.")
        sys.exit(1)

    try:
        gl = gitlab.Gitlab(url=GITLAB_URL, private_token=token)
        gl.auth()
        return gl
    except Exception as e:
        print(f"Error: Connection to GitLab failed: {e}")
        sys.exit(1)


def check_labels_cache(latest_label_name):
    """Abort if labels.md is missing or out of date with the latest label."""
    cache_file = get_labels_cache_path()
    update_script = get_update_labels_script_path()

    if not os.path.isfile(cache_file):
        print(f"Label cache {cache_file} not found, run {update_script}.")
        sys.exit(1)

    try:
        with open(cache_file, "r", encoding="utf-8") as f:
            content = f.read()
        if latest_label_name not in content:
            print(f"{latest_label_name} missing from {cache_file},"
                  f"Run {update_script} to update it.")
            sys.exit(1)
    except OSError as e:
        print(f"Warning: Could not read '{cache_file}': {e}")
        sys.exit(1)

def build_parser():
    """Build command line argument parser."""
    parser = argparse.ArgumentParser(
        description="Update QEMU GitLab issue labels and post triage comments."
    )
    parser.add_argument(
        "-t", "--token",
        dest="token",
        default=os.getenv("GITLAB_TOKEN"),
        help="Your personal access token with 'api' scope."
    )
    parser.add_argument(
        "-l", "--label",
        dest="labels",
        action="append",
        default=[],
        help="Label(s) to add (repeatable or comma-separated)"
    )
    parser.add_argument(
        "-c", "--comment",
        dest="comment",
        default=None,
        help="Comment note to post on the issue"
    )
    parser.add_argument(
        "--force-comment",
        dest="force_comment",
        action="store_true",
        help="Bypass comment policy validation (human override only)."
    )
    parser.add_argument(
        "issue",
        type=int,
        help="Issue ID (e.g. 4488)"
    )
    return parser


def main():
    parser = build_parser()
    args = parser.parse_args()

    labels_to_add = parse_labels(args.labels)
    if not labels_to_add and not args.comment:
        print("Error: Nothing to do. Specify --label and/or --comment.")
        sys.exit(1)

    # Enforce QEMU issue triage comment policy
    if args.comment and not args.force_comment:
        comment_lower = args.comment.lower()
        is_needs_info = any("Workflow::Needs Info" in lbl for lbl in labels_to_add)
        is_cve_deferral = "cve" in comment_lower
        is_duplicate_or_related = any(k in comment_lower for k in [
            "duplicate", "related", "companion issue"
        ])
        if not (is_needs_info or is_cve_deferral or is_duplicate_or_related):
            print("Error: Comments are only permitted when requesting missing information "
                  "(with 'Workflow::Needs Info'), flagging CVE assessment for human review, "
                  "or identifying potential duplicate / related issues. "
                  "Do not post status or conversational comments (use --force-comment to override).",
                  file=sys.stderr)
            sys.exit(1)

        lower_c = args.comment.lower().strip()
        # Reject boilerplate greetings/thank-yous
        if any(lower_c.startswith(prefix) for prefix in ["thank you", "thanks", "hello", "hi "]):
            print("Error: Conversational boilerplate ('Thank you...', 'Hello...') is prohibited "
                  "by project policy. Keep request concise and specific.",
                  file=sys.stderr)
            sys.exit(1)

    gl = authenticate_gitlab(args.token)

    try:
        project = gl.projects.get(PROJECT_PATH)
    except gitlab.exceptions.GitlabGetError as e:
        print(f"Error: Failed to access project '{PROJECT_PATH}': {e}")
        sys.exit(1)

    # Fetch all project labels via API
    try:
        api_labels = project.labels.list(all=True)
    except Exception as e:
        print(f"Error fetching project labels: {e}")
        sys.exit(1)

    # Assume the label with the highest id is latest added label and
    # check that the label cache has it.
    if api_labels:
        latest_label = max(api_labels, key=lambda label: label.id)
        check_labels_cache(latest_label.name)

    # Validate requested labels against project labels from API
    if labels_to_add:
        valid_label_names = {lbl.name for lbl in api_labels}
        invalid = [lbl for lbl in labels_to_add if lbl not in valid_label_names]
        if invalid:
            print(f"Error: Unknown label(s) for {PROJECT_PATH}:")
            for inv in invalid:
                matches = difflib.get_close_matches(inv, valid_label_names, n=1, cutoff=0.6)
                if matches:
                    matches_str = ", ".join(repr(m) for m in matches)
                    print(f"  - {repr(inv)} (Did you mean: {matches_str}?)")
                else:
                    print(f"  - {repr(inv)} (No similar valid labels found)")
            sys.exit(1)

    # Fetch issue
    try:
        issue = project.issues.get(args.issue)
    except gitlab.exceptions.GitlabGetError as e:
        print(f"Error: Issue #{args.issue} not found in '{PROJECT_PATH}': {e}")
        sys.exit(1)

    # Apply labels if requested
    if labels_to_add:
        current_labels = list(issue.labels)
        new_labels = list(current_labels)
        for lbl in labels_to_add:
            if lbl not in new_labels:
                new_labels.append(lbl)
        if new_labels != current_labels:
            issue.labels = new_labels
            try:
                issue.save()
            except gitlab.exceptions.GitlabUpdateError as e:
                print(f"Error updating labels on #{args.issue}: {e}")
                sys.exit(1)

    # Post comment if requested
    if args.comment:
        comment_text = args.comment.strip()
        if BOT_SIGNATURE not in comment_text:
            comment_text = f"{comment_text}\n\n{BOT_SIGNATURE}"
        try:
            issue.notes.create({"body": comment_text})
        except gitlab.exceptions.GitlabCreateError as e:
            print(f"Error posting comment to #{args.issue}: {e}")
            sys.exit(1)

    print(f"Updated issue #{issue.iid}: {issue.web_url}")
    if labels_to_add:
        print(f"  Current Labels: {issue.labels}")
    if args.comment:
        print("  Comment added.")


if __name__ == "__main__":
    main()
