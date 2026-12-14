#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -e

script_path=$(cd "$(dirname -- "$0")"; pwd)
labels_file="${script_path}/../assets/labels.md"

echo "Fetching labels from qemu-project/qemu..."

# Create headers
echo -e "Label | Description\n---|---" > "$labels_file"

# Process data and strip any accidental internal pipes to protect the Markdown structure
glab api "projects/qemu-project%2Fqemu/labels" --paginate | \
    jq -r '.[] | [ .name, (.description // "") ] | map(gsub("\\|"; "\\|")) | "\(.[0]) | \(.[1])"' >> "$labels_file"

echo "Labels cached in $labels_file"
