
#!/usr/bin/env bash
set -euo pipefail

# Example wrapper. Edit variables below and run: bash run_all.sh
NS3_ROOT="${NS3_ROOT:-/home/o/ns-allinone-3.43/ns-3.43}"
OUT_DIR="${OUT_DIR:-./ns3_results}"
PROTO="${PROTO:-1}"        # 0:Cubic 1:NewReno 2:BBR 3:DCTCP
K="${K:-4}"
DATA_RATE="${DATA_RATE:-50Mbps}"
DELAY="${DELAY:-10us}"
MODE="${MODE:-0}"
FLOWS="${FLOWS:-75}"
MON_START="${MON_START:-0}"
SIM_STOP="${SIM_STOP:-30}"
APP_RATE="${APP_RATE:-500Mbps}"
PKT_SIZE="${PKT_SIZE:-1460}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
python3 "$SCRIPT_DIR/pipeline.py" \
  --ns3-root "$NS3_ROOT" \
  --protocol "$PROTO" \
  --k "$K" \
  --data-rate "$DATA_RATE" \
  --delay "$DELAY" \
  --mode "$MODE" \
  --flows "$FLOWS" \
  --mon-start "$MON_START" \
  --sim-stop "$SIM_STOP" \
  --app-rate "$APP_RATE" \
  --pkt-size "$PKT_SIZE" \
  --out-dir "$OUT_DIR" \
  --convert-to xlsx \
  --plot
