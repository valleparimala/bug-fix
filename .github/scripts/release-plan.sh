#!/usr/bin/env bash
# Decides whether the daily release runs, picks its tag and writes the release notes (change list).
#
#   release-plan.sh <force:true|false> <notes-file>
#
# Tags: vYYYY.MM.DD (UTC date of the run); a second release on the same day gets .1, then .2, ...
# The change list is every commit on the released branch since the previous release tag (all history
# for the first release). Without new commits the release is skipped unless forced.
# Prints key=value lines (release, tag, previous, commits) for $GITHUB_OUTPUT.
set -euo pipefail
force="${1:-false}"
notes="${2:?notes file}"
tag_glob='v[0-9][0-9][0-9][0-9].[0-9][0-9].[0-9][0-9]*'

previous="$(git tag --merged HEAD --list "$tag_glob" --sort=-v:refname | head -n 1)"
if [ -n "$previous" ]; then
  range="$previous..HEAD"
  commits="$(git rev-list --count "$range")"
else
  range="HEAD"
  commits="$(git rev-list --count HEAD)"
fi

if [ "$commits" -eq 0 ] && [ "$force" != "true" ]; then
  echo "release=false"
  echo "previous=$previous"
  echo "commits=0"
  exit 0
fi

base="v$(date -u +%Y.%m.%d)"
tag="$base"
n=0
while git rev-parse -q --verify "refs/tags/$tag" >/dev/null; do
  n=$((n + 1))
  tag="$base.$n"
done

{
  if [ -n "$previous" ]; then
    echo "## Changes since $previous"
  else
    echo "## Changes (first release)"
  fi
  echo
  if [ "$commits" -eq 0 ]; then
    echo "No new commits (forced release)."
  else
    # Newest first; merge commits are skipped (their PR commits are listed individually).
    git log --no-merges --format='- %s (%h, %an)' "$range"
    merges="$(git log --merges --format='- %s (%h)' "$range")"
    if [ -n "$merges" ]; then
      echo
      echo "### Merged pull requests"
      echo
      echo "$merges"
    fi
  fi
} > "$notes"

echo "release=true"
echo "tag=$tag"
echo "previous=$previous"
echo "commits=$commits"
