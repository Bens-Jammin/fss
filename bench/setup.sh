#!/usr/bin/env bash
set -euo pipefail

# bench/setup.sh - prepare the WideDeep benchmark tree and/or index it with a given fss build.
#
# Usage:
#   bench/setup.sh --fss <path-to-fss-binary> --tree <tree-dir> --state-dir <state-dir> [--tree-only] [--reset-state] [--no-init]
#
# Modes:
#   (default)      Create/reuse the tree, prepare isolated state dir, run `fss init`, verify NEEDLE.
#   --tree-only    Create/reuse the tree only. No --fss/--state-dir needed.
#   --reset-state  Remove state dir contents (DB/config/run dir) before use, so the next init is clean.
#   --no-init      Prepare/reset state and env only; do not run init or verify. Useful as hyperfine --prepare.
#
# The WideDeep tree is: 100x100 dirs, 10 files per leaf (~100,000 files), with NEEDLE in the final leaf.
# Builds must not share a database or config: use a separate --state-dir per build.

usage() {
  echo "Usage: $0 [--fss <fss-binary>] --tree <tree-dir> [--state-dir <state-dir>] [--tree-only] [--reset-state] [--no-init]" >&2
  exit 2
}

FSS_BIN=""
TREE_DIR=""
STATE_DIR="${FSS_BENCH_STATE_DIR:-}"
TREE_ONLY=0
RESET_STATE=0
NO_INIT=0

while [ $# -gt 0 ]; do
  case "$1" in
    --fss) FSS_BIN="$2"; shift 2 ;;
    --tree) TREE_DIR="$2"; shift 2 ;;
    --state-dir) STATE_DIR="$2"; shift 2 ;;
    --tree-only) TREE_ONLY=1; shift ;;
    --reset-state) RESET_STATE=1; shift ;;
    --no-init) NO_INIT=1; shift ;;
    -h|--help) usage ;;
    *) echo "Unknown arg: $1" >&2; usage ;;
  esac
done

[ -n "$TREE_DIR" ] || { echo "--tree is required" >&2; usage; }

if [ "$TREE_ONLY" -eq 0 ] && [ "$NO_INIT" -eq 0 ]; then
  [ -n "$FSS_BIN" ] || { echo "--fss is required (or use --tree-only/--no-init)" >&2; usage; }
fi
if [ "$TREE_ONLY" -eq 0 ]; then
  [ -n "$STATE_DIR" ] || { echo "--state-dir is required (isolates db/config per build)" >&2; usage; }
fi
if [ -n "$FSS_BIN" ]; then
  FSS_BIN="$(cd "$(dirname "$FSS_BIN")" && pwd)/$(basename "$FSS_BIN")"
  if [ ! -x "$FSS_BIN" ]; then
    echo "fss binary not found or not executable: $FSS_BIN" >&2
    exit 1
  fi
fi

mkdir -p "$TREE_DIR"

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

if [ "$TREE_ONLY" -eq 1 ]; then
  echo "Tree ready (tree-only mode)."
  exit 0
fi

# ---------------------------------------------------------------------------
# Isolate DB and config per build.
#
# DB path: engine resolves ../../databases relative to CWD (see engine/src/utils.cpp).
#   => run from $STATE_DIR/ws/run so ../../databases resolves to $STATE_DIR/databases.
# Config/register: engine uses XDG_DATA_HOME/fssdata on Linux (see engine/src/settings.hpp).
#   CLI connect state uses dirs::config_dir() ($XDG_CONFIG_HOME or ~/.config).
#   => set XDG_DATA_HOME, XDG_CONFIG_HOME, and HOME under $STATE_DIR.
# ---------------------------------------------------------------------------
if [ "$RESET_STATE" -eq 1 ]; then
  # Remove only state (db/config/run cwd), keep tree.
  rm -rf "$STATE_DIR/databases" "$STATE_DIR/home" "$STATE_DIR/xdg-data" "$STATE_DIR/xdg-config" "$STATE_DIR/ws"
fi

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

if [ "$NO_INIT" -eq 1 ]; then
  echo "State reset/ready for $STATE_DIR (no-init mode)."
  exit 0
fi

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