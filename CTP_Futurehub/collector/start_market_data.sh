#!/usr/bin/env bash
set -eu
cd -- "$(dirname -- "$0")"
exec ./run_futures.sh --run
