#!/usr/bin/env bash
# Build Prometheus (Prometheus-Launcher + PrometheusCore.dll) for Windows x64 from Linux
# using the repository's Nix flake inside a Docker container. Mirrors the MinGW CI job.
#
# Verified 2026-12-16 with Docker on WSL2/x86_64. Needs Docker with network access;
# no Nix, MSVC or vcpkg on the host.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cache="${XDG_CACHE_HOME:-$HOME/.cache}/prometheus-build"
mkdir -p "$cache/vcpkg-downloads" "$cache/vcpkg-cache"

# Nix's devShell does not put perl on PATH, but vcpkg's openssl portfile needs it.
# The downloads/cache mounts keep vcpkg tarballs and built packages across runs
# (a fresh container every time, the /nix volume keeps the Nix store).
docker run --rm --network host \
  -v "$repo:/src" \
  -v prom-nix:/nix \
  -v "$cache/vcpkg-downloads:/root/.vcpkg/root/downloads" \
  -v "$cache/vcpkg-cache:/root/.cache/vcpkg" \
  -w /src nixos/nix \
  sh -c 'git config --global --add safe.directory /src; exec nix --extra-experimental-features "nix-command flakes" develop .#default --command bash -c '"'"'
    set -e
    for d in /nix/store/*-perl-5.*/bin; do [ -d "$d" ] && export PATH="$d:$PATH"; done
    cmake --preset Release-MinGW
    cmake --build output/Release --target Prometheus-Launcher
  '"'"''

echo "Built: $repo/output/Release/bin/Prometheus.exe and PrometheusCore.dll"
