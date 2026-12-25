#!/usr/bin/env bash

# Publish a directory of generated files to the repository of prebuilt files
# (https://github.com/alialib/alia-prebuilt), as a tag that contains nothing
# else. If the tag already exists, this does nothing. It's meant to be run by CI.
#
# Usage: publish_prebuilt.sh <tag> <directory>
#
# DEPLOY_KEY must be set to a private SSH key that can write to the repository.
# PREBUILT_REMOTE can be set to publish to another repository (e.g., a local one
# for testing), in which case DEPLOY_KEY isn't needed.

set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 <tag> <directory>" >&2
    exit 1
fi
tag="$1"
directory="$(cd "$2" && pwd)"

work_dir="$(mktemp -d)"
trap 'rm -rf "$work_dir"' EXIT

if [ -n "${PREBUILT_REMOTE:-}" ]; then
    remote="$PREBUILT_REMOTE"
else
    remote="git@github.com:alialib/alia-prebuilt.git"
    if [ -z "${DEPLOY_KEY:-}" ]; then
        echo "DEPLOY_KEY isn't set." >&2
        exit 1
    fi
    (umask 077 && printf '%s\n' "$DEPLOY_KEY" > "$work_dir/key")
    # This is GitHub's public key, as listed at https://api.github.com/meta.
    echo "github.com ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl" \
        > "$work_dir/known_hosts"
    export GIT_SSH_COMMAND="ssh -i $work_dir/key -o IdentitiesOnly=yes \
        -o UserKnownHostsFile=$work_dir/known_hosts \
        -o StrictHostKeyChecking=yes"
fi

tag_exists() {
    [ -n "$(git ls-remote --tags "$remote" "refs/tags/$tag")" ]
}

if tag_exists; then
    echo "$tag has already been published."
    exit 0
fi

# Make a commit with no history that only has these files.
git init --quiet "$work_dir/repo"
cp -R "$directory/." "$work_dir/repo/"
cd "$work_dir/repo"
git add --all --force .
git -c user.name="Alia CI" -c user.email="ci@alia.invalid" \
    commit --quiet --message "Add $tag"
git -c tag.gpgSign=false tag "$tag"

if ! git push --quiet "$remote" "refs/tags/$tag"; then
    # Another run may have published the same files in the meantime.
    if tag_exists; then
        echo "$tag was published by another run."
        exit 0
    fi
    exit 1
fi
echo "Published $tag."
