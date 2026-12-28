#!/usr/bin/env bash
set -euo pipefail

# bench/setup.sh - prepare the WideDeep benchmark tree and index it with a given fss build.
#
# Usage:
#   bench/setup.sh --fss <path-to-fss-binary> --tree <tree-dir> --state-dir <state-dir>
#
# Creates the WideDeep tree (100x100 dirs, 10 files per leaf, NEEDLE in final leaf)
# if it does not already exist, then builds the fss index for it using the provided
# binary. The binary is run with isolated config/data directories and a dedicated
# working directory so that two builds do not share a database or config.
#
# Environment:
#   FSS_BENCH_STATE_DIR  Optional. If --state-dir is not given, used as the state dir.
#                        A per-build state dir is REQUIRED to isolate DB/config.

usage() {
  echo "Usage: $0 --fss <fss-binary> --tree <tree-dir> --state-dir <state-dir>" >&2
  exit 2
}

FSS_BIN=""
TREE_DIR=""
STATE_DIR="${FSS_BENCH_STATE_DIR:-}"

while [ $# -gt 0 ]; do
  case "$1" in
    --fss) FSS_BIN="$2"; shift 2 ;;
    --tree) TREE_DIR="$2"; shift 2 ;;
    --state-dir) STATE_DIR="$2"; shift 2 ;;
    -h|--help) usage ;;
    *) echo "Unknown arg: $1" >&2; usage ;;
  esac
done

[ -n "$FSS_BIN" ] || { echo "--fss is required" >&2; usage; }
[ -n "$TREE_DIR" ] || { echo "--tree is required" >&2; usage; }
[ -n "$STATE_DIR" ] || { echo "--state-dir is required (isolates db/config per build)" >&2; usage; }

FSS_BIN="$(cd "$(dirname "$FSS_BIN")" && pwd)/$(basename "$FSS_BIN")"
if [ ! -x "$FSS_BIN" ]; then
  echo "fss binary not found or not executable: $FSS_BIN" >&2
  exit 1
fi

mkdir -p "$TREE_DIR" "$STATE_DIR"

# ---------------------------------------------------------------------------
# WideDeep tree: 100 x 100 directories, 10 files per leaf = ~100,000 files.
# Needle placed in the final leaf. Reused if already present.
# ---------------------------------------------------------------------------
if [ ! -f "$TREE_DIR/wide_deep/100/100/NEEDLE" ]; then
  echo "Creating WideDeep benchmark tree at $TREE_DIR/wide_deep ..."
  rm -rf "$TREE_DIR/wide_deep"
  mkdir -p "$TREE_DIR/wide_deep"

  # Create 10,000 directories and 100,000 files without expanding huge globs
  # (brace expansion would exceed ARG_MAX on Linux).
  python3 - "$TREE_DIR/wide_deep" <<'PY'
import os, sys

root = sys.argv[1]
for i in range(1, 101):
    for j in range(1, 101):
        d = os.path.join(root, f"{i:03d}", f"{j:03d}")
        os.makedirs(d, exist_ok=True)
        for k in range(1, 11):
            open(os.path.join(d, f"file_{k:02d}"), "a").close()
open(os.path.join(root, "100", "100", "NEEDLE"), "a").close()
PY
else
  echo "Reusing existing WideDeep benchmark tree at $TREE_DIR/wide_deep"
fi

echo "Wide-deep file count:"
find "$TREE_DIR/wide_deep" -type f | wc -l
echo "Needle:"
find "$TREE_DIR/wide_deep" -name NEEDLE -print

# ---------------------------------------------------------------------------
# Isolate DB and config per build.
#
# DB path: engine resolves ../../databases relative to CWD (see engine/src/utils.cpp).
#   => run from $STATE_DIR/ws/run so ../../databases resolves to $STATE_DIR/databases.
# Config/register: engine uses XDG_DATA_HOME/fssdata on Linux (see engine/src/settings.hpp).
#   CLI connect state uses dirs::config_dir() ($XDG_CONFIG_HOME or ~/.config).
#   => set XDG_DATA_HOME, XDG_CONFIG_HOME, and HOME under $STATE_DIR.
# ---------------------------------------------------------------------------
export HOME="$STATE_DIR/home"
export XDG_DATA_HOME="$STATE_DIR/xdg-data"
export XDG_CONFIG_HOME="$STATE_DIR/xdg-config"
mkdir -p "$HOME" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" "$STATE_DIR/ws/run"

# Sanity: confirm the DB will land under the state dir (not shared).
EXPECTED_DB_DIR="$(cd "$STATE_DIR/ws/run" && python3 -c 'import os; print(os.path.normpath(os.path.join(os.getcwd(),"..","..","databases")))' )"
case "$EXPECTED_DB_DIR" in
  "$STATE_DIR"/*) ;;
  *)
    echo "ERROR: expected DB dir to be under $STATE_DIR but got $EXPECTED_DB_DIR" >&2
    exit 1
    ;;
esac

echo "Indexing with: $FSS_BIN"
echo "  tree:      $TREE_DIR/wide_deep"
echo "  state:     $STATE_DIR"
echo "  db dir:    $EXPECTED_DB_DIR (isolated)"
echo "  XDG_DATA:  $XDG_DATA_HOME"

# Build the index. Run from the isolated CWD so the DB path resolves into STATE_DIR.
(
  cd "$STATE_DIR/ws/run"
  "$FSS_BIN" init --root "$TREE_DIR/wide_deep"
)

# Verify the index can actually find the needle before benchmarking.
needle_out="$(
  cd "$STATE_DIR/ws/run"
  "$FSS_BIN" find --pattern NEEDLE --root "$TREE_DIR/wide_deep"
)"
echo "$needle_out"
if ! printf '%s\n' "$needle_out" | grep -q "NEEDLE"; then
  echo "ERROR: indexed build did not return NEEDLE for pattern NEEDLE" >&2
  exit 1
fi

echo "Setup complete for $FSS_BIN"