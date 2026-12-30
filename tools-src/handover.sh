#!/bin/bash
# On GitHub: puts build/kernel.bin where the frame looks for it, with its version and what is new in it.
# That branch always has one commit, so that old systems do not pile up.
set -e
git config user.name "picoframe"
git config user.email "noreply@anthropic.com"
printf '%s\n%s\n' "$(git rev-list --count HEAD)" "$(git log -1 --format=%s)" > build/version.txt
system=$(git hash-object -w build/kernel.bin)
version=$(git hash-object -w build/version.txt)
tree=$(printf '100644 blob %s\tkernel.bin\n100644 blob %s\tversion.txt\n' "$system" "$version" | git mktree)
git push -q -f origin "$(git commit-tree "$tree" -m "The system of $(git rev-parse --short HEAD)"):refs/heads/frame-build"
