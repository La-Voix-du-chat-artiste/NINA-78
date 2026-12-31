#!/bin/sh
# Stück data-root backup: config, pages, templates, assets, snippets
# (live + revisions), snapshots, drafts/studio history/audit. Ephemeral
# sessions, rate counters, locks and in-flight job files are excluded.
# Usage: sh stuck/deploy/backup.sh /var/lib/stueck/site /var/backups/stueck-site.tar.gz
set -eu
DATA="${1:-/var/lib/stueck/site}"
OUT="${2:-stueck-site.tar.gz}"
if [ ! -d "$DATA" ]; then
    echo "backup: data root not found: $DATA" >&2
    exit 1
fi
case "$DATA" in
    /*) ;;
    *) echo "backup: data root must be an absolute path" >&2; exit 1 ;;
esac
mkdir -p "$(dirname "$OUT")"
tar -C "$DATA" -czf "$OUT" \
    --exclude='./state/sessions' \
    --exclude='./state/rate' \
    --exclude='./state/jobs' \
    --exclude='*.lock' \
    --exclude='./state/tmp*' \
    .
echo "backup: wrote $OUT"
