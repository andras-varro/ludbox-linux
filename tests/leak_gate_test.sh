#!/bin/bash
#
# leak_gate_test.sh — runs the build-host leak gate's own controls (tests/leak_gate.sh --self-test).
# The real scan needs artifacts and a local deny file, so it is not part of the host gate; release.sh
# runs it. Host-only, no device, no root, no network.
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
exec bash "$SCRIPT_DIR/leak_gate.sh" --self-test
