#!/bin/sh
set -eu
# Task coordinates already start at 1. Keep paths out of shell source text.
exec "$BYTR_ROOT/build/bytr" --root "$BYTR_ROOT" \
    --at "$BYTR_FILE:$BYTR_ROW:$BYTR_COLUMN" --config "${BYTR_CONFIG:-Game}"
