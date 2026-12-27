#!/bin/bash
# Work folders for branches, all in one place
# Every extra checkout lives in <repo>/worktrees/<branch> (ignored through .git/info/exclude),
# never in the home folder, and holds no build output: firmware builds happen in the one shared build tree.
#
#   tools/worktree.sh add <branch> [<from>]   a work folder for <branch> (made from <from>, default dev, if it's new)
#   tools/worktree.sh finish <branch>         the folder goes (plain `git worktree remove`, never --force); the branch stays
#   tools/worktree.sh list                    every work folder: where, branch, age in days, clean or not
#   tools/worktree.sh check                   one line for the harness: old or stray folders, and Puffs' size on disk
#
# finish refuses a folder with uncommitted or untracked files, and a branch whose commits are on no other branch and
# not merged into dev, unless --kept is given (its commits stay on the branch either way: nothing is ever lost).
set -u
REPO=$(git -C "$(dirname "$0")/.." rev-parse --path-format=absolute --git-common-dir 2>/dev/null) ||
    REPO=$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null) ||   # an installed copy: the repo it runs in
    { echo "not in the Puffs repo"; exit 2; }
REPO=$(dirname "$REPO")
WT="$REPO/worktrees"
MAX_DAYS=${PUFFS_WORKTREE_DAYS:-7}

excluded() { grep -qx '/worktrees/' "$REPO/.git/info/exclude" 2>/dev/null || echo '/worktrees/' >> "$REPO/.git/info/exclude"; }

age_days() {   # days since the folder's last commit or change, whichever is newer
    local d=$1 c m now
    now=$(date +%s)
    c=$(git -C "$d" log -1 --format=%ct 2>/dev/null || echo 0)
    m=$(stat -f %m "$d" 2>/dev/null || echo 0)
    [ "$m" -gt "$c" ] && c=$m
    echo $(( (now - c) / 86400 ))
}

each() {   # path<TAB>branch, the main checkout left out
    git -C "$REPO" worktree list --porcelain | awk -v main="$REPO" '
        /^worktree /{p=substr($0,10)} /^branch /{b=substr($0,8); sub("refs/heads/","",b)} /^detached/{b="(detached)"}
        /^$/{ if (p != main) print p "\t" b; p=""; b="" } END{ if (p != "" && p != main) print p "\t" b }'
}

case "${1:-}" in
add)
    b=${2:?branch}; from=${3:-dev}; excluded
    d="$WT/$b"
    [ -e "$d" ] && { echo "already there: $d"; exit 0; }
    if git -C "$REPO" show-ref -q --verify "refs/heads/$b"; then git -C "$REPO" worktree add -q "$d" "$b"
    else git -C "$REPO" worktree add -q -b "$b" "$d" "$from"; fi && echo "$d"
    ;;
finish)
    b=${2:?branch}; kept=${3:-}
    d=$(each | awk -F'\t' -v b="$b" '$2==b{print $1; exit}')
    [ -n "$d" ] || { echo "no work folder for $b"; exit 1; }
    [ -z "$(git -C "$d" status --porcelain)" ] || { echo "refused: $d has uncommitted or untracked files"; git -C "$d" status --short | head; exit 1; }
    only=$(git -C "$REPO" rev-list "$b" --not $(git -C "$REPO" for-each-ref --format='%(refname)' refs/heads | grep -vx "refs/heads/$b") | wc -l | tr -d ' ')
    if [ "$only" -gt 0 ] && ! git -C "$REPO" merge-base --is-ancestor "$b" dev && [ "$kept" != "--kept" ]; then
        echo "refused: $only commit(s) of $b are on no other branch and not in dev (they stay on $b; add --kept to finish anyway)"; exit 1
    fi
    git -C "$REPO" worktree remove "$d" && echo "finished: $d (branch $b kept)"
    ;;
list)
    each | while IFS=$'\t' read -r p b; do
        s=clean; [ -n "$(git -C "$p" status --porcelain 2>/dev/null)" ] && s=changes
        case "$p" in "$WT"/*) w=in;; *) w=STRAY;; esac
        echo "$w $(age_days "$p")d $s $b $p"
    done
    ;;
check)
    n=0; old=0; stray=0
    while IFS=$'\t' read -r p b; do
        n=$((n + 1))
        [ "$(age_days "$p")" -gt "$MAX_DAYS" ] && old=$((old + 1))
        case "$p" in "$WT"/*) ;; *) stray=$((stray + 1));; esac
    done < <(each)
    kb=$(du -sk "$REPO" "$HOME"/puffs-* 2>/dev/null | awk '{s+=$1} END{print s+0}')
    free=$(df -k "$HOME" | awk 'NR==2{print $4}')
    echo "worktrees: $n work folders, $old older than ${MAX_DAYS} days, $stray outside worktrees/; Puffs on disk $((kb / 1048576)) GB, free $((free / 1048576)) GB"
    ;;
*)
    sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; exit 2
    ;;
esac
