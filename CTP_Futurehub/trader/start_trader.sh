#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
umask 077
if [[ ${1:-} == --run && $# == 1 ]]; then
    mkdir -p logs
    exec ./build/futures_trader --run 2> >(tee -a logs/trader.log >&2)
fi
exec ./build/futures_trader "${@:---check-config}"
