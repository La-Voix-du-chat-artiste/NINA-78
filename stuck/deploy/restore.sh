#!/bin/sh
# Stück data-root restore. Stop stueck.service and stueck-worker.service first,
# restore into an empty directory, verify, then move it into place.
# Usage: sh stuck/deploy/restore.sh /var/backups/stueck-site.tar.gz /var/lib/stueck/site
set -eu
ARCHIVE="${1:?usage: restore.sh <archive.tar.gz> <target-dir>}"
TARGET="${2:?usage: restore.sh <archive.tar.gz> <target-dir>}"
if [ ! -f "$ARCHIVE" ]; then
    echo "restore: archive not found: $ARCHIVE" >&2
    exit 1
fi
if [ -e "$TARGET" ] && [ -n "$(ls -A "$TARGET" 2>/dev/null)" ]; then
    echo "restore: target must be absent or empty: $TARGET" >&2
    exit 1
fi
mkdir -p "$TARGET"
tar -C "$TARGET" -xzf "$ARCHIVE"
# Lock files are created on demand by the next request; keep permissions tight.
find "$TARGET" -type d -exec chmod 700 {} + 2>/dev/null || true
find "$TARGET" -type f -exec chmod 600 {} + 2>/dev/null || true
echo "restore: extracted $ARCHIVE into $TARGET"
echo "restore: verify config.json/snapshots/CURRENT, then start stueck.service + stueck-worker.service"
