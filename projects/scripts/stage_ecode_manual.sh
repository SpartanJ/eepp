#!/usr/bin/env bash
# Stage the upstream docs into a package's assets/manual directory.
set -euo pipefail
[[ $# == 1 ]] || { echo "Usage: $0 <package-assets/manual>" >&2; exit 1; }

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
repo=${ECODE_MANUAL_CHECKOUT:-}
if [[ -z $repo ]]; then
    repo="$stage/checkout"
    git init -q "$repo"
    git -C "$repo" fetch -q --depth=1 https://github.com/SpartanJ/ecode.git "${ECODE_MANUAL_REF:-main}"
    ref=FETCH_HEAD
else
    ref=${ECODE_MANUAL_REF:-HEAD}
fi
commit=$(git -C "$repo" rev-parse --verify "$ref^{commit}")
mkdir "$stage/docs-root"
git -C "$repo" archive "$commit" -- docs README.md CODE_OF_CONDUCT.md CONTRIBUTING.md LICENSE | tar -xf - -C "$stage/docs-root"
test -f "$stage/docs-root/docs/lsp.md"
# The web README starts with a decorative HTML title.
if head -1 "$stage/docs-root/README.md" | grep -q '^<h1'; then
    { printf '# ecode\n'; sed '1,/^<\/h1>/d' "$stage/docs-root/README.md"; } > "$stage/README.md"
    mv "$stage/README.md" "$stage/docs-root/README.md"
fi
for name in formatter lsp; do
    sed -e 's@README.md##plugins-configuration-files-location@README.md#plugins-configuration-files-location@g' \
        -e 's@](#language-support-table)@](../README.md#language-support-table)@g' \
        "$stage/docs-root/docs/$name.md" > "$stage/$name.md"
    mv "$stage/$name.md" "$stage/docs-root/docs/$name.md"
done
printf 'Source: https://github.com/SpartanJ/ecode/tree/%s\n' "$commit" > "$stage/docs-root/UPSTREAM.txt"

dest="$1/upstream"
rm -rf "$dest"
mkdir -p "$dest"
cp -R "$stage/docs-root"/. "$dest"/
printf 'Bundled ecode manual at %s\n' "$commit"
