# Building the offline branch on Linux (Docker)

The release build is a Windows x64 executable (`Prometheus.exe`, the launcher) plus `PrometheusCore.dll`
(the injected library). They are cross-compiled with the repository's Nix flake (`.#default` shell,
`Release-MinGW` preset: llvm-mingw + vcpkg `x64-mingw-static`).

CI uses `nix develop .#build`, which runs cmake inside the shell hook. On a machine without Nix, Docker works
too:

```bash
./scripts/build-docker.sh
```

What the script does and why:

- `nixos/nix` image + named volume `prom-nix:/nix` so the store is not downloaded again on every run.
- `--network host` (the default bridge in this environment stalled on some vcpkg downloads).
- `flake` needs `git config --global --add safe.directory /src`, otherwise libgit2 refuses the bind mount.
- The `.#default` dev shell does not contain `perl`, which vcpkg's `openssl` portfile requires; the script
  prepends a `perl-5.*` from the store to `PATH`.
- vcpkg tarballs and the binary cache are mounted from `~/.cache/prometheus-build` so they survive the
  throwaway container. A slow source (e.g. sourceware.org) can be pre-fetched into `vcpkg-downloads` under the
  file name vcpkg prints (`bzip2-1.0.8.tar.gz`) and will be validated by its hash.

Outputs end up in `output/Release/bin/` (`Prometheus.exe`, `PrometheusCore.dll`, `gen/`). The directory is
git-ignored. Files written by the container are owned by root; remove the folder with
`docker run --rm -v "$PWD:/src" nixos/nix rm -rf /src/output` if needed.

The build takes ~8-15 minutes on 16 cores the first time (vcpkg builds openssl, freetype, imgui, ...); after
warm caches only the C++ compile is left (~1 minute).
