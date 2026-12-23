#!/usr/bin/env bash
# Build, flash, capture the boot, and print a validation summary in one contiguous
# run. The capture starts immediately after flash and pulses EN, so the boot is
# caught from t=0 without the latency gaps of separate build/flash/capture steps.
set -euo pipefail
 cd "$(dirname "$0")/.."

PORT="${PORT:-/dev/ttyUSB0}"
SECS="${SECS:-45}"
LOG="${LOG:-.tmp/serial.log}"
PY="${IDF_PYTHON_ENV_PATH:-/opt/esp/python_env/idf6.1_py3.12_env}/bin/python3"

. /opt/esp/idf/export.sh
idf.py -p "$PORT" flash

 "$PY" - "$PORT" "$SECS" "$LOG" <<'PY'
import sys, time, serial
port, secs, log = sys.argv[1], float(sys.argv[2]), sys.argv[3]
s = serial.Serial(port, 115200, timeout=1)
s.setDTR(False); s.setRTS(True); time.sleep(0.2); s.setRTS(False)
end = time.time() + secs
buf = b""
while time.time() < end:
    chunk = s.read(4096)
    if chunk:
        buf += chunk
open(log, "wb").write(buf)
print(f"captured {len(buf)} bytes -> {log}")
PY

# Analysis: a missing match is not an error, so relax errexit here.
set +e
echo "--- health (want 0) ---"
printf 'abort/loop:     '; grep -acE 'abort\(\)|Waiting on I2C' "$LOG"
printf 'gpio_pullup_en: '; grep -ac 'gpio_pullup_en' "$LOG"
printf 'TWDT warning:   '; grep -ac 'TWDT already initialized' "$LOG"
echo "--- cycle ---"
sed 's/\r//g' "$LOG" | grep -aE 'Forecast updated|Content displayed|Data has been deserialized|sta ip' | tail -8
