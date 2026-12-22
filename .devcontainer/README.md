# ESP32 dev container (ESP-IDF)

Drop-in dev container for an ESP32-family C++ project using Espressif's official
`espressif/idf` image (ESP-IDF, all chip toolchains, prepared Python venv).

Copy `devcontainer.json` to `<your-project>/.devcontainer/devcontainer.json`
and run **Dev Containers: Reopen in Container**.

## USB / serial: yes, you must map devices

A container does not inherit the host's USB devices; the board's serial port has
to be granted explicitly. The config uses the broad-but-bounded pattern:

- `--device-cgroup-rule=c 188:* rmw` — any `/dev/ttyUSB*` (FTDI, CP210x, CH340
  bridge chips; major 188 is the dynamic range for USB-serial converters).
- `--device-cgroup-rule=c 207:* rmw` — any `/dev/ttyACM*` (cdc-acm; native
  USB-Serial-JTAG on ESP32-S2/S3/C3; major 207).
- bind-mount of `/dev` so the nodes themselves are visible inside.

This covers either board style without config edits, and a replug that renumbers
the port needs no container rebuild. Alternatives:

- **Tighter:** `"runArgs": ["--device=/dev/ttyUSB0"]` (or `ttyACM0`). Precise,
  but Docker refuses to start if the node is absent, and you edit the config
  whenever the port changes. Check yours first: `ls -l /dev/ttyUSB* /dev/ttyACM*`.
- **Blunt:** `"runArgs": ["--privileged"]`. Works for everything, grants more
  than needed.
- **No device mapping at all:** expose the port over TCP on the host
  (`socat`/`ser2net`) and flash with
  `idf.py --port 'rfc2217://host.docker.internal:4000' flash monitor`. Required
  on Docker Desktop (macOS/Windows), which has no USB passthrough; on Linux/WSL2
  it's a fine fallback if device mapping misbehaves.

Root is the container user because the image defines no non-root user and serial
nodes are `root:dialout 0660`. If you ever want non-root, add a host udev rule
widening the port's mode and match the group GID in the container.

## First run in the new project

1. Create the project (`idf.py create-project` from `esp-idf-template`, or your
   own tree), then reopen in the container.
2. Pick the chip once: `idf.py set-target esp32` (or `esp32s3`, `esp32c3`, …).
3. `idf.py build`, `idf.py flash monitor`. First build fetches managed
   components over the network.

The ESP-IDF extension (`espressif.esp-idf-extension`) and C/C++ extensions install
automatically; the `idf.*` settings already point the extension at the image's
pre-installed IDF, so no setup wizard path-hunting is needed.

## Tuning (optional)

- **Image size:** `release-v6.1` carries toolchains for every chip (~4.2 GB pull).
  For a single chip, build Espressif's `tools/docker/Dockerfile` with
  `--build-arg IDF_INSTALL_TARGETS=esp32 --build-arg IDF_CLONE_BRANCH_OR_TAG=release/v6.1`
  and reference the local tag instead.
- **Build speed:** ccache is enabled in the image (`IDF_CCACHE_ENABLE=1`) but
  lives in the container filesystem; add a named volume (e.g. `IDF_CCACHE_DIR`)
  if you rebuild often.
- **Debugging:** JTAG debugging needs OpenOCD; add its port to `forwardPorts`
  when you get there.

## Environment wiring

The image entrypoint sources `export.sh` only for processes the container
launches itself, so shells reached via `docker exec` (VS Code terminals,
agents, CI) would otherwise lack `idf.py`. `containerEnv` therefore declares
the environment directly — Python venv, `idf.py`, xtensa toolchain, cmake —
for every shell, and `postCreateCommand` smoke-tests the result. If the image
rotates toolchain versions and the pinned paths go stale, refresh any shell
with `source $IDF_PATH/export.sh`.