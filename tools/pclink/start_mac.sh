#!/bin/sh
# SportDesk Link auf dem Mac starten (braucht uv: https://docs.astral.sh/uv/)
#   ./start_mac.sh -v     mit Ausgabe im Terminal
#   ./start_mac.sh        nur Log in pclink.log
cd "$(dirname "$0")" || exit 1
exec uv run --quiet --python 3.12 --with-requirements requirements-mac.txt python pclink.py "$@"
