#!/bin/sh
#
# Regenerate TCG test reference files.
#
# SPDX-License-Identifier: GPL-2.0-or-later

set -eu

usage() {
    cat <<EOF
Usage: ./run $(basename "$0") [-n] <test-name-or-stub>

Regenerate TCG reference (.ref) files for tests matching <test-name-or-stub>.
This script must be executed from inside a QEMU build directory using the './run' wrapper.

Options:
  -n         Dry run (print commands without executing or overwriting files)
  -h         Show this help message
EOF
    exit "${1:-1}"
}

DRY_RUN=0

while getopts "nh" opt; do
    case "$opt" in
        n) DRY_RUN=1 ;;
        h) usage 0 ;;
        *) usage 1 ;;
    esac
done
shift $((OPTIND - 1))

if [ $# -lt 1 ]; then
    usage 1
fi

TEST_PATTERN="$1"

# Must be run using the ./run wrapper which provides MESON_SOURCE_ROOT and MESON_BUILD_ROOT
if [ -z "${MESON_SOURCE_ROOT:-}" ] || [ -z "${MESON_BUILD_ROOT:-}" ]; then
    echo "Error: MESON_SOURCE_ROOT or MESON_BUILD_ROOT is not set." >&2
    echo "This script must be executed from inside a build directory using the './run' wrapper, e.g.:" >&2
    echo "  cd <build-dir> && ./run \$PWD/../scripts/tests/regen-reference.sh ${TEST_PATTERN}" >&2
    exit 1
fi

SRC_ROOT="$MESON_SOURCE_ROOT"
BUILD_DIR="$MESON_BUILD_ROOT"

# Ensure we are inside the build directory
if [ ! -f "build.ninja" ] || [ "$(pwd -P)" != "$(cd "$BUILD_DIR" && pwd -P)" ]; then
    echo "Error: This script must be executed from inside the build directory." >&2
    echo "Please cd into your build directory and run via './run'." >&2
    exit 1
fi

echo "!!! Warning: about to regenerate with TCG !!!"
echo "You should verify the real hardware generates the same reference files where you can"

# Query meson test list
TEST_LIST=$(meson test --suite tcg --list "*${TEST_PATTERN}*" | grep -v "plugin")

while IFS= read -r line; do
    case "$line" in
        *" / "*)
            test_name="${line##* / }"
            case "$test_name" in
                *-linux-user-*)
                    arch="${test_name%%-linux-user-*}"
                    test_base="${test_name#*-linux-user-}"

                    qemu_bin="./qemu-${arch}"
                    test_bin="tests/tcg/${test_name}.test"
                    ref_file="${SRC_ROOT}/tests/tcg/${arch}/${test_base}.ref"

                    echo "${qemu_bin} ${test_bin} > ${ref_file}"
                    if [ "$DRY_RUN" -eq 0 ]; then
                        "${qemu_bin}" "${test_bin}" > "${ref_file}"
                    fi
                    ;;
            esac
            ;;
    esac
done <<EOF
$TEST_LIST
EOF
