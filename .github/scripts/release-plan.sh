#!/usr/bin/env bash
# Decides whether a release runs, picks its tag and writes the release notes (change list).
#
#   release-plan.sh <force:true|false> <notes-file> [version]
#
# Tag: `version` when given (v1.4.0, v1.4.0-rc.1, ...; it must not exist yet), otherwise vYYYY.MM.DD
# (UTC date of the run), with .1, .2, ... for further releases the same day.
# The change list is every commit on the released branch since the nearest earlier release tag (all
# history for the first release). Without new commits the release is skipped unless forced.
# Prints key=value lines (release, tag, previous, commits) for $GITHUB_OUTPUT.
set -euo pipefail
force="${1:-false}"
notes="${2:?notes file}"
version="${3:-}"

# The nearest release tag behind HEAD, whatever its scheme (dated or chosen versions sort differently,
# so history decides, not the tag name).
previous="$(git describe --tags --abbrev=0 --match 'v[0-9]*' HEAD 2>/dev/null || true)"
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

if [ -n "$version" ]; then
  if ! [[ "$version" =~ ^v[0-9]+(\.[0-9]+){1,3}(-[0-9A-Za-z.]+)?$ ]]; then
    echo "::error title=Release version::'$version' is not a version tag (expected e.g. v1.4.0 or v1.4.0-rc.1)" >&2
    exit 1
  fi
  if git rev-parse -q --verify "refs/tags/$version" >/dev/null; then
    echo "::error title=Release version::tag $version already exists" >&2
    exit 1
  fi
  tag="$version"
else
  base="v$(date -u +%Y.%m.%d)"
  tag="$base"
  n=0
  while git rev-parse -q --verify "refs/tags/$tag" >/dev/null; do
    n=$((n + 1))
    tag="$base.$n"
  done
fi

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
