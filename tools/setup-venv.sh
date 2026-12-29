#!/bin/sh
# Create .venv/ at the repository's root and install the OpenGroove tool deps. Run once after clone.
# Idempotent: re-runs just reinstall.
set -e
cd "$(dirname "$0")/.."
PY=${PY:-python3}
if ! command -v "$PY" >/dev/null 2>&1; then
	echo "setup-venv: python3 not found" >&2
	exit 1
fi
if [ ! -d .venv ]; then
	echo "+ $PY -m venv .venv"
	"$PY" -m venv .venv
fi
# .venv/bin/python -m pip install --upgrade pip >/dev/null
echo "+ pip install -r tools/requirements.txt"
.venv/bin/python -m pip install --quiet --upgrade -r tools/requirements.txt
echo "done: .venv  (run tools via .venv/bin/python tools/...)"