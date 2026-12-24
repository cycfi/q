#!/bin/bash
###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################
# Draws and publishes Q's build grid, status/build.svg on the www branch, and
# the README's Build badge, status/build_badge.svg. Q's builds are spread over
# workflows that run on different changes, so the grid takes each one's latest
# develop run: this run for the workflow calling it, the latest completed run
# for the others. Cells are prefixed Q or QPlug. The badge is build.yml's.
#
# A job cancelled before it got a runner takes the result local_macos.py left
# on the commit, if any, and its cell is marked "(local)". A job that ran
# keeps its own result. Needs GH_TOKEN, and runs from the repository root.

set -euo pipefail

workflows=(
   "build.yml:Q"
   "q_plug.yml:QPlug"
   "q_plug-backends.yml:QPlug"
)

: > jobs.jsonl
for entry in "${workflows[@]}"; do
   wf=${entry%%:*}
   prefix=${entry#*:}
   run=$(gh run list -R "$GITHUB_REPOSITORY" -w "$wf" -b develop -L 20 \
      --json databaseId,status,event,headSha \
      --jq "[.[] | select(.event != \"pull_request\")
         | select(.databaseId == $GITHUB_RUN_ID or .status == \"completed\")][0]
         | select(.) | \"\(.databaseId) \(.headSha)\"")
   if [ -z "$run" ]; then
      echo "No develop run of $wf yet"
      continue
   fi
   read -r id sha <<< "$run"
   local_results=$(gh api "repos/$GITHUB_REPOSITORY/commits/$sha/status?per_page=100" \
      --jq '[.statuses[] | {(.context): .state}] | add // {}')
   gh api "repos/$GITHUB_REPOSITORY/actions/runs/$id/jobs" --paginate \
      --jq '.jobs[] | {name, conclusion, steps: (.steps | length)}' \
      | jq -c --argjson local "$local_results" --arg wf "$wf" --arg prefix "$prefix" '
         $local["local / \($wf) / \(.name)"] as $result
         | .name = "\($prefix) \(.name)"
         | if .conclusion == "cancelled" and .steps == 0
              and ($result == "success" or $result == "failure")
           then .conclusion = $result | .name += " (local)" else . end
         | {name, conclusion}' > "$wf.jsonl"
   cat "$wf.jsonl" >> jobs.jsonl
done

images=(build.svg)
if [ -f build.yml.jsonl ]; then
   python3 .github/scripts/status_badge.py --label Build \
      --exclude ' Status$' --out build_badge.svg build.yml.jsonl
   if [ -f build_badge.svg ]; then
      images+=(build_badge.svg)
   fi
fi

python3 .github/scripts/status_grid.py --title "Q build" \
   --exclude ' Status$' --out build.svg jobs.jsonl
bash .github/scripts/publish_status.sh "${images[@]}"
