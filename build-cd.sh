#!/bin/bash
# build-cd.sh CD.iso: build/os2pb.iso, your copy of the OS/2 CD with patches/ applied. The original is only read.
I=$(realpath "${1:?image of the CD}"); cd "$(dirname "$0")" && mkdir -p build && exec podman run --rm --security-opt label=disable --network none -v "$PWD":/p -v "$I":/cd.iso:ro -w /p os2-pb1400-build \
 sh -c 'python3 remaster/remaster.py /cd.iso build/os2pb.iso patches/*.patch'
