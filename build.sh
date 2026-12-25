#!/bin/bash
# build.sh [make arguments]: build/boot/os2.elf. The container image: podman build -t os2-pb1400-build tools
cd "$(dirname "$0")" && exec podman run --rm --security-opt label=disable --network none -v "$PWD":/p -w /p/boot os2-pb1400-build make "$@"
