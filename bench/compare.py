#!/usr/bin/env python3
"""
bench/compare.py - compare two hyperfine JSON exports and gate on regression.

Usage:
  python3 bench/compare.py --base base.json --pr pr.json [--threshold 0.10] [--name "fss find --pattern NEEDLE"]

Reads hyperfine's JSON format (the file produced by `hyperfine --export-json ...`).
Compares median wall-clock times (seconds) from .results[0].median.

Writes a markdown table to $GITHUB_STEP_SUMMARY when set, and always prints it to stdout.
Exits 0 when the PR is within threshold, exits 1 when it regresses beyond threshold.
Exits 2 on usage/data errors.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import sys
from typing import Any


def load_hyperfine(path: str) -> dict[str, Any]:
    with open(path, "r", encoding="utf-8") as f:
        data = json.load(f)
    if not isinstance(data, dict) or "results" not in data or not data["results"]:
        raise ValueError(f"{path}: not a hyperfine JSON export (missing .results[0])")
    result = data["results"][0]
    for key in ("median", "mean", "min", "max", "stddev"):
        if key not in result:
            raise ValueError(f"{path}: missing .results[0].{key}")
    return result


def fmt_seconds(s: float) -> str:
    # hyperfine reports seconds; show ms for readability at this scale
    ms = s * 1000.0
    if ms >= 1000:
        return f"{s:.3f} s"
    return f"{ms:.2f} ms"


def pct(delta: float, base: float) -> float:
    if base == 0:
        return math.inf if delta > 0 else 0.0
    return (delta / base) * 100.0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True, help="hyperfine JSON for baseline/base build")
    ap.add_argument("--pr", required=True, help="hyperfine JSON for PR build")
    ap.add_argument(
        "--threshold",
        type=float,
        default=float(os.environ.get("BENCH_REGRESSION_THRESHOLD", "0.10")),
        help="Allowed slowdown as a fraction (default: 0.10 = 10%%). Env: BENCH_REGRESSION_THRESHOLD",
    )
    ap.add_argument("--name", default="fss find --pattern NEEDLE", help="Benchmark name for the report")
    args = ap.parse_args(argv)

    if args.threshold < 0:
        print("threshold must be >= 0", file=sys.stderr)
        return 2

    try:
        base = load_hyperfine(args.base)
        pr = load_hyperfine(args.pr)
    except Exception as e:
        print(f"error: {e}", file=sys.stderr)
        return 2

    base_med = float(base["median"])
    pr_med = float(pr["median"])
    delta = pr_med - base_med
    delta_pct = pct(delta, base_med)
    threshold_pct = args.threshold * 100.0

    regressed = delta_pct > threshold_pct
    status = "FAIL (regression)" if regressed else "PASS"

    # Also show mean/stddev for context; gate is on median per requirements.
    lines = []
    lines.append(f"### FSS benchmark: {args.name}")
    lines.append("")
    lines.append("| Metric | Base | PR | Delta |")
    lines.append("|---|---:|---:|---:|")
    lines.append(
        f"| Median (gate) | {fmt_seconds(base_med)} | {fmt_seconds(pr_med)} | {delta_pct:+.2f}% |"
    )
    lines.append(
        f"| Mean | {fmt_seconds(float(base['mean']))} | {fmt_seconds(float(pr['mean']))} | {pct(float(pr['mean']) - float(base['mean']), float(base['mean'])):+.2f}% |"
    )
    lines.append(
        f"| Stddev | {fmt_seconds(float(base['stddev']))} | {fmt_seconds(float(pr['stddev']))} | - |"
    )
    lines.append(
        f"| Min | {fmt_seconds(float(base['min']))} | {fmt_seconds(float(pr['min']))} | - |"
    )
    lines.append(
        f"| Max | {fmt_seconds(float(base['max']))} | {fmt_seconds(float(pr['max']))} | - |"
    )
    lines.append("")
    lines.append(f"**Threshold:** {threshold_pct:.2f}% slower than base (median)")
    lines.append(f"**Result:** {status}")

    if regressed:
        lines.append("")
        lines.append(
            f"> PR median is {delta_pct:.2f}% slower than base, which exceeds the {threshold_pct:.2f}% threshold."
        )
    else:
        lines.append("")
        lines.append(
            f"> PR median is within the {threshold_pct:.2f}% threshold ({delta_pct:+.2f}% vs base)."
        )

    report = "\n".join(lines) + "\n"
    sys.stdout.write(report)

    summary_path = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary_path:
        with open(summary_path, "a", encoding="utf-8") as f:
            f.write(report)
            if not report.endswith("\n"):
                f.write("\n")

    return 1 if regressed else 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))