
#!/usr/bin/env python3
"""
End-to-end pipeline:
1) Runs ns-3 simulation (scratch/setup.cc) with provided arguments.
2) Converts generated scratch/*.txt files to .xlsx (or .csv).
3) Plots CWND graphs from the converted files.

Assumptions:
- Your ns-3 tree has ./ns3 front-end and the simulation is scratch/setup.cc
- setup.cc writes output files under scratch/, e.g. TcpXxx_* .txt (RTT, CWND, etc.)
- You have Python with pandas, matplotlib, openpyxl (for xlsx) installed.

Example:
python3 pipeline.py \
  --ns3-root /path/to/ns-3.43 \
  --protocol 2 --k 4 --data-rate 50Mbps --delay 10us \
  --mode 0 --flows 75 --mon-start 0 --sim-stop 30 \
  --app-rate 500Mbps --pkt-size 1460 \
  --out-dir /path/to/output \
  --convert-to xlsx \
  --plot
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

PROTOCOL_MAP = {
    0: "TcpCubic",
    1: "TcpNewReno",
    2: "TcpBbr",
    3: "TcpDctcp",
}

def run(cmd, cwd=None):
    print(f"[RUN] {cmd}")
    res = subprocess.run(cmd, cwd=cwd, shell=True)
    if res.returncode != 0:
        raise SystemExit(res.returncode)

def main():
    ap = argparse.ArgumentParser(description="Run ns-3 -> convert -> plot pipeline")
    ap.add_argument("--ns3-root", required=True, help="Path to ns-3 root (where ./ns3 exists)")
    ap.add_argument("--protocol", type=int, choices=[0,1,2,3], required=True, help="0:Cubic, 1:NewReno, 2:BBR, 3:DCTCP")
    ap.add_argument("--k", type=int, required=True)
    ap.add_argument("--data-rate", required=True, help="e.g., 50Mbps")
    ap.add_argument("--delay", required=True, help="e.g., 10us")
    ap.add_argument("--mode", type=int, required=True)
    ap.add_argument("--flows", type=int, required=True)
    ap.add_argument("--mon-start", type=float, required=True)
    ap.add_argument("--sim-stop", type=float, required=True)
    ap.add_argument("--app-rate", required=True)
    ap.add_argument("--pkt-size", type=int, required=True)
    ap.add_argument("--out-dir", required=True, help="Where to copy results and generated plots")
    ap.add_argument("--convert-to", choices=["xlsx","csv"], default="xlsx")
    ap.add_argument("--skip-sim", action="store_true", help="Skip running ns-3 (use existing scratch outputs)")
    ap.add_argument("--plot", action="store_true", help="Also generate a CWND plot from produced files")
    args = ap.parse_args()

    ns3_root = Path(args.ns3_root).expanduser().resolve()
    out_dir = Path(args.out_dir).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    proto_name = PROTOCOL_MAP[args.protocol]

    # 1) Run ns-3
    if not args.skip_sim:
        run(f'./ns3 run scratch/setup.cc -- {args.protocol} {args.k} {args.data_rate} {args.delay} {args.mode} {args.flows} {args.mon_start} {args.sim_stop} {args.app_rate} {args.pkt_size}',
            cwd=str(ns3_root))

    scratch_dir = ns3_root / "scratch"
    if not scratch_dir.exists():
        print(f"[ERROR] scratch dir not found under {ns3_root}", file=sys.stderr)
        return 2

    # 2) Copy relevant output files to out_dir/<protocol>/
    proto_out = out_dir / proto_name
    proto_out.mkdir(parents=True, exist_ok=True)

    # Files pattern (based on setup.cc conventions): TcpXxx_* and results_*.txt
    for p in scratch_dir.glob(f"{proto_name}_*.txt"):
        shutil.copy2(p, proto_out / p.name)
    # results file
    for p in scratch_dir.glob(f"results_{proto_name}.txt"):
        shutil.copy2(p, proto_out / p.name)

    # 3) Convert .txt -> .xlsx or .csv (recursively)
    this_dir = Path(__file__).parent.resolve()
    conv = this_dir / "convert_cli.py"
    run(f'python3 "{conv}" --folder "{proto_out}" --to {args.convert_to}')

    # 4) Plot (optional): plot any *cwnd.xlsx (or csv) under proto_out
    if args.plot:
        graph = this_dir / "graph_line_cli.py"
        ylabel = "CWND (Bytes)" if "cwnd" in "".join([p.name for p in proto_out.glob("*.xlsx")]) else "Value"
        out_png = proto_out / f"{proto_name}_cwnd.png"
        run(f'python3 "{graph}" --folder "{proto_out}" --pattern "*cwnd.{args.convert_to}" --title "{proto_name} - CWND" --xlabel "Time (s)" --ylabel "{ylabel}" --out "{out_png}"')
        print(f"[OK] Plot saved to: {out_png}")

    print(f"[DONE] Outputs in: {proto_out}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
