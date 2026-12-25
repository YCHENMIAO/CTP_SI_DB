#!/usr/bin/env bash
set -eu
cd -- "$(dirname -- "$0")"
exec ./build/futures_collector "${@:-"--check-config"}"
