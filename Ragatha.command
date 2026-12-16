#!/bin/zsh
set -e
cd "$(dirname "$0")"
export PATH="/opt/homebrew/bin:/usr/local/share/dotnet:$PATH"
./ember run Demo -- --scene circus --ragatha
