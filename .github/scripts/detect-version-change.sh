#!/usr/bin/env bash
# Writes changed=true|false and version=X.Y.Z to $GITHUB_OUTPUT. The version
# is project(... VERSION X.Y.Z) in CMakeLists.txt; a release happens when a
# push changes it, or when the workflow is started by hand.
set -euo pipefail

version_of() { grep -oP '^project\(\S+ VERSION \K[0-9]+\.[0-9]+\.[0-9]+' ; }

current=$(version_of < CMakeLists.txt)
if [ -z "$current" ]; then
    echo "No project(... VERSION x.y.z) in CMakeLists.txt" >&2
    exit 1
fi

if [ "${GITHUB_EVENT_NAME:-}" = workflow_dispatch ]; then
    changed=true
    echo "Manual run requested for version $current"
else
    before=${BEFORE_SHA:-}
    if [[ ! $before =~ ^[0-9a-f]{40}$ ]] || [[ $before =~ ^0+$ ]]; then
        # First push of the branch: nothing to compare with. Release by
        # hand (Actions → Release → Run workflow) or with the next bump.
        previous=$current
    else
        previous=$(git show "$before:CMakeLists.txt" | version_of || true)
    fi
    changed=$([ "$current" != "$previous" ] && echo true || echo false)
    echo "Version: $previous -> $current (changed: $changed)"
fi

{
    echo "changed=$changed"
    echo "version=$current"
} >> "$GITHUB_OUTPUT"
