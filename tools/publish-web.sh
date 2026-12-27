#!/bin/sh
# Publish only committed web files. Preserve Pages-only previews and recovery URLs.
set -eu

cd "$(git rev-parse --show-toplevel)"
tmp=$(mktemp -d)
cleanup() {
    for dir in "$tmp/main" "$tmp/pages"; do
        if [ -f "$dir/.git" ]; then git worktree remove --force "$dir"; fi
    done
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
refresh_refs() {
    git fetch origin main:refs/remotes/origin/main gh-pages:refs/remotes/origin/gh-pages
}

for attempt in 1 2 3; do
    refresh_refs
    main=$(git rev-parse origin/main)
    pages=$(git rev-parse origin/gh-pages)
    git worktree add --quiet --detach "$tmp/main" "$main"
    git worktree add --quiet --detach "$tmp/pages" "$pages"
    (
        cd "$tmp/main"
        node tests/agent_llfx.mjs
        node tools/llfx-distribution.mjs --refresh
        node tools/llfx-distribution.mjs
        node tests/installer.mjs
        git add web
        if ! git diff --cached --quiet; then
            git commit -m "Refresh Basic Pack and LLFX checksums from the active catalog"
        fi
    )
    source=$(git -C "$tmp/main" rev-parse HEAD)
    # These directories are exact mirrors. An omission from main is a removal.
    git -C "$tmp/pages" rm --quiet -r --ignore-unmatch -- modules basic
    # Retire the withdrawn firmware on Pages while preserving other Pages-only files.
    for retired in firmware/0.5.0-dryduck firmware/0.6.0-parallel firmware/0.7.8; do
        test ! -e "$tmp/main/web/$retired"
        git -C "$tmp/pages" rm --quiet -r --ignore-unmatch -- "$retired"
    done
    # Remove the retired NAM converter from the current site and the frozen editor preview.
    preview=previews/0.6.2-ui-0fd745ea97ca
    if [ -f "$tmp/pages/$preview/nam-backup.js" ]; then
        git -C "$tmp/pages" apply --index --unidiff-zero "$tmp/main/tools/retire-preview-nam-backup.patch"
    fi
    git -C "$tmp/pages" rm --quiet --ignore-unmatch -- nam-backup.js "$preview/nam-backup.js"
    git archive "$source:web" > "$tmp/web.tar"
    # Keep the byte-identical engineering reference on main only.
    git -C "$tmp/pages" rm --quiet -r --ignore-unmatch -- firmware/0.9.5
    tar --exclude=firmware/0.9.5 -xf "$tmp/web.tar" -C "$tmp/pages"
    test ! -e "$tmp/pages/firmware/0.9.5"
    node "$tmp/main/tools/editor-offline.mjs" "$tmp/pages"
    git -C "$tmp/pages" add -f -A
    if ! git -C "$tmp/pages" diff --cached --quiet; then
        git -C "$tmp/pages" commit -m "Deploy COMPUTE web distribution from ${source}"
    fi
    site=$(git -C "$tmp/pages" rev-parse HEAD)
    for dir in basic modules; do
        test "$(git rev-parse "$source:web/$dir")" = "$(git rev-parse "$site:$dir")"
    done

    # Start over from both new heads if another publisher won the race.
    refresh_refs
    if [ "$main" = "$(git rev-parse origin/main)" ] &&
       [ "$pages" = "$(git rev-parse origin/gh-pages)" ]; then
        if git push --atomic origin "$source:refs/heads/main" "$site:refs/heads/gh-pages"; then
            echo "Published main $source and gh-pages $site"
            exit 0
        fi
        refresh_refs
        if [ "$main" = "$(git rev-parse origin/main)" ] &&
           [ "$pages" = "$(git rev-parse origin/gh-pages)" ]; then
            exit 1
        fi
    fi
    echo "Publication raced another push (attempt $attempt), reloading both branches" >&2
    git worktree remove --force "$tmp/main"
    git worktree remove --force "$tmp/pages"
done
exit 1
