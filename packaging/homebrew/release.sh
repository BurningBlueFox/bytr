#!/usr/bin/env bash
# Run from a clean checkout. "test" uses a disposable Homebrew runner.
set -euo pipefail

version=$(<VERSION)
[[ $version =~ ^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$ ]] || { echo "Invalid VERSION" >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

formula() {
    local url=$1 file=$2 tap=$3 sha
    sha=$(shasum -a 256 "$file" | cut -d ' ' -f 1)
    mkdir -p "$tap/Formula"
    sed -e "s|@URL@|$url|" -e "s|@SHA256@|$sha|" \
        packaging/homebrew/bytr.rb.in > "$tap/Formula/bytr.rb"
    ruby -c "$tap/Formula/bytr.rb"
}

if [[ ${1:-} == test ]]; then
    archive="$work/bytr-$version.tar.gz"
    git archive --format=tar.gz --prefix="bytr-$version/" -o "$archive" HEAD
    brew tap-new --no-git bytr/ci
    formula "file://$archive" "$archive" "$(brew --repository bytr/ci)"
    brew install --build-from-source bytr/ci/bytr
    brew test bytr/ci/bytr
    exit 0
fi

if [[ ${1:-} != publish || ${GITHUB_REPOSITORY:-} != BurningBlueFox/bytr ||
      ${GITHUB_REF:-} != refs/heads/main || ! -d tap/.git ]]; then
    echo "Publishing requires the main branch and a checkout of the Homebrew tap." >&2
    exit 1
fi

git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git fetch origin main --tags
if [[ $(git rev-parse HEAD) != $(git rev-parse origin/main) ]]; then
    # A failed job may already have pushed its single, tagged VERSION bump.
    if [[ $(git rev-parse origin/main^) == $(git rev-parse HEAD) &&
          $(git diff --name-only HEAD origin/main) == VERSION &&
          $(git tag --points-at origin/main) == "v$(git show origin/main:VERSION)" ]]; then
        git checkout --detach origin/main
        version=$(<VERSION)
    else
        echo "A newer commit is on main. Skipping this older run."
        exit 0
    fi
fi

# A rerun on an already-tagged commit repairs the release or tap without a bump.
latest=$(git tag --list --sort=-v:refname | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | head -1 || true)
if [[ $latest == "v$version" && $(git rev-list -n 1 "$latest") != $(git rev-parse HEAD) ]]; then
    version="${version%.*}.$((${version##*.} + 1))"
    echo "$version" > VERSION
    git commit -m "Release Bytr $version" -- VERSION
fi
tag="v$version"
if [[ -n $latest && $(printf '%s\n' "$latest" "$tag" | sort -V | tail -1) != "$tag" ]]; then
    echo "VERSION is older than $latest" >&2
    exit 1
fi
if ! git show-ref --quiet --verify "refs/tags/$tag"; then
    git tag "$tag"
    git push --atomic origin HEAD:refs/heads/main "refs/tags/$tag"
fi

asset="bytr-$version.tar.gz"
if ! gh release view "$tag" >/dev/null 2>&1; then
    git archive --format=tar.gz --prefix="bytr-$version/" -o "$work/$asset" HEAD
    gh release create "$tag" "$work/$asset" --verify-tag --title "Bytr $version" --generate-notes
fi
url="https://github.com/$GITHUB_REPOSITORY/releases/download/$tag/$asset"
curl --fail --silent --show-error --location --retry 5 --retry-all-errors "$url" -o "$work/download.tar.gz"
cmp VERSION <(tar -xOzf "$work/download.tar.gz" "bytr-$version/VERSION")
formula "$url" "$work/download.tar.gz" tap
git -C tap add Formula/bytr.rb
if ! git -C tap diff --cached --quiet; then
    git -C tap -c user.name="$(git config user.name)" -c user.email="$(git config user.email)" \
        commit -m "bytr $version"
    git -C tap push origin HEAD:main
fi
