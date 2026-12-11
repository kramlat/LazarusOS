#!/usr/bin/env bash
# Tool version verification script for System 7.1 build
set -euo pipefail

# Color output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

# Parse arguments
GCC_MIN_VERSION="${1:-7.0}"
PYTHON_MIN_VERSION="${2:-3.6}"

# Version comparison function
version_ge() {
    # Returns 0 if $1 >= $2
    printf '%s\n%s\n' "$2" "$1" | sort -V -C
}

# Extract version number from string
extract_version() {
    echo "$1" | grep -oE '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -1
}

echo "Checking build tool versions..."
echo ""

# Check GCC
if ! command -v gcc >/dev/null 2>&1; then
    echo -e "${RED}✗ GCC not found${NC}"
    exit 1
fi

GCC_VERSION=$(gcc --version | head -1)
GCC_NUM=$(extract_version "$GCC_VERSION")

if version_ge "$GCC_NUM" "$GCC_MIN_VERSION"; then
    echo -e "${GREEN}✓ GCC $GCC_NUM${NC} (minimum: $GCC_MIN_VERSION)"
else
    echo -e "${RED}✗ GCC $GCC_NUM${NC} - requires >= $GCC_MIN_VERSION"
    exit 1
fi

# The UEFI loader is cross-built with mingw
if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    echo -e "${GREEN}✓ x86_64-w64-mingw32-gcc available${NC}"
else
    echo -e "${RED}✗ x86_64-w64-mingw32-gcc not found${NC}"
    echo "  Install: sudo apt-get install gcc-mingw-w64-x86-64"
    exit 1
fi

# Python and Perl drive the resource and disk-image generators
for tool in python3 perl; do
    if command -v "$tool" >/dev/null 2>&1; then
        echo -e "${GREEN}✓ $tool available${NC}"
    else
        echo -e "${RED}✗ $tool not found${NC}"
        exit 1
    fi
done

# QEMU (optional): for running the disk image
if command -v qemu-system-x86_64 >/dev/null 2>&1; then
    echo -e "${GREEN}✓ qemu-system-x86_64 available${NC}"
else
    echo -e "${YELLOW}⚠ qemu-system-x86_64 not found${NC} (optional, for running the image)"
fi

echo ""
echo "Build tools OK"
