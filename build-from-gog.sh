#!/usr/bin/env bash
# Main from-source build pipeline — delegates to scripts/build-from-gog.sh.
exec "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/scripts/build-from-gog.sh" "$@"
