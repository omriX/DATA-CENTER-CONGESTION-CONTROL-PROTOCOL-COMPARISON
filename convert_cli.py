
#!/usr/bin/env python3
import argparse
import os
import sys
import pandas as pd

def convert_folder(folder: str, to: str = "xlsx"):
    if to not in {"xlsx", "csv"}:
        raise ValueError("--to must be 'xlsx' or 'csv'")
    converted = []
    for root, _, files in os.walk(folder):
        for filename in files:
            if filename.endswith(".txt"):
                file_path = os.path.join(root, filename)
                try:
                    # Try tab-separated first; fall back to any whitespace
                    try:
                        df = pd.read_csv(file_path, sep="\t", engine="python", header=None)
                    except Exception:
                        df = pd.read_csv(file_path, delim_whitespace=True, engine="python", header=None)
                    # Decide output name
                    if to == "xlsx":
                        new_path = os.path.join(root, filename[:-4] + ".xlsx")
                        df.to_excel(new_path, index=False, header=False)
                    else:
                        new_path = os.path.join(root, filename[:-4] + ".csv")
                        df.to_csv(new_path, index=False, header=False)
                    converted.append((file_path, new_path))
                except Exception as e:
                    print(f"[WARN] Failed to convert {file_path}: {e}", file=sys.stderr)
    return converted

def main():
    ap = argparse.ArgumentParser(description="Convert all .txt files in a folder (recursively) to XLSX or CSV.")
    ap.add_argument("--folder", "-f", required=True, help="Root folder to scan")
    ap.add_argument("--to", choices=["xlsx","csv"], default="xlsx", help="Output format")
    args = ap.parse_args()
    conv = convert_folder(args.folder, args.to)
    if not conv:
        print("[INFO] No .txt files found to convert.")
    else:
        for src, dst in conv:
            print(f"Converted {src} -> {dst}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
