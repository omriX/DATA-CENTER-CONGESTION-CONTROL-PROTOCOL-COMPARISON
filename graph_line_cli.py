
#!/usr/bin/env python3
import argparse
import glob
import os
import re
import sys
import pandas as pd
import matplotlib.pyplot as plt

def load_xy_from_excel(path):
    df = pd.read_excel(path, header=None).dropna()
    # Heuristics: first col is X (time), second is Y (value). If more cols exist, use first two.
    x = df.iloc[:, 0]
    y = df.iloc[:, 1]
    return x, y

def auto_label_from_filename(path):
    name = os.path.basename(path)
    # e.g., TcpBbr_cwnd.xlsx -> "TcpBbr CWND"
    label = re.sub(r"[_\-]+", " ", os.path.splitext(name)[0])
    return label

def main():
    ap = argparse.ArgumentParser(description="Plot line graph(s) from one or more XLSX/CSV files.")
    ap.add_argument("--folder", "-f", help="Folder to search for files (uses --pattern).")
    ap.add_argument("--pattern", "-p", default="*cwnd.*", help="Glob pattern under --folder (default: *cwnd.*)")
    ap.add_argument("--files", "-i", nargs="*", default=[], help="Specific files to include (in addition to any matches under --folder)")
    ap.add_argument("--labels", "-l", nargs="*", default=[], help="Optional labels (same order as --files). If omitted, labels derive from filenames.")
    ap.add_argument("--title", "-t", default="NS-3 Line Graph", help="Plot title")
    ap.add_argument("--xlabel", default="Time (s)")
    ap.add_argument("--ylabel", default="Value")
    ap.add_argument("--out", "-o", default="out.png", help="Output image path")
    args = ap.parse_args()

    paths = []
    if args.folder:
        for path in glob.glob(os.path.join(args.folder, "**", args.pattern), recursive=True):
            if os.path.isfile(path) and (path.endswith(".xlsx") or path.endswith(".csv")):
                paths.append(path)
    paths.extend(args.files or [])
    # De-duplicate while preserving order
    seen = set()
    unique_paths = []
    for p in paths:
        if p not in seen:
            unique_paths.append(p)
            seen.add(p)

    if not unique_paths:
        print("[ERROR] No input files found.", file=sys.stderr)
        return 2

    plt.figure(figsize=(10,5))
    for idx, path in enumerate(unique_paths):
        try:
            if path.endswith(".xlsx"):
                x, y = load_xy_from_excel(path)
            else:
                df = pd.read_csv(path, header=None)
                df = df.dropna()
                x = df.iloc[:, 0]
                y = df.iloc[:, 1]
            label = args.labels[idx] if idx < len(args.labels) else auto_label_from_filename(path)
            plt.plot(x, y, label=label)
        except Exception as e:
            print(f"[WARN] Skipping {path}: {e}", file=sys.stderr)

    plt.xlabel(args.xlabel)
    plt.ylabel(args.ylabel)
    plt.title(args.title)
    plt.legend()
    plt.grid(True)
    plt.tight_layout()
    plt.savefig(args.out, dpi=300)
    print(f"[OK] Saved plot to {args.out}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
