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
# The macOS jobs run nightly on a Mac, not on GitHub: local_macos.py leaves
# their results on the commit it built, as statuses. The grid takes them from
# the newest develop commit that has any. Needs GH_TOKEN, and runs from the
# repository root.

set -euo pipefail

workflows=(
   "build.yml:Q"
   "q_plug.yml:QPlug"
   "q_plug-backends.yml:QPlug"
)

: > jobs.jsonl

# {"<workflow>": [{name, conclusion}, ...], ...} of the last nightly run.
local_results='{}'
for sha in $(gh api "repos/$GITHUB_REPOSITORY/commits?sha=develop&per_page=30" \
      --jq '.[].sha'); do
   found=$(gh api "repos/$GITHUB_REPOSITORY/commits/$sha/status?per_page=100" \
      --jq '[.statuses[]
         | select(.context | test("^local / [^/]+ / .+ \\((Intel|ARM)\\)$"))
         | (.context | split(" / ")) as $c
         | {wf: $c[1], name: ($c[2:] | join(" / ")), conclusion: .state}]
         | group_by(.wf)
         | map({(.[0].wf): map({name, conclusion})}) | add // {}')
   if [ "$found" != "{}" ]; then
      local_results=$found
      break
   fi
done

for entry in "${workflows[@]}"; do
   wf=${entry%%:*}
   prefix=${entry#*:}
   run=$(gh run list -R "$GITHUB_REPOSITORY" -w "$wf" -b develop -L 20 \
      --json databaseId,status,event \
      --jq "[.[] | select(.event != \"pull_request\")
         | select(.databaseId == $GITHUB_RUN_ID or .status == \"completed\")][0]
         | select(.) | .databaseId")
   if [ -z "$run" ]; then
      echo "No develop run of $wf yet"
      continue
   fi
   gh api "repos/$GITHUB_REPOSITORY/actions/runs/$run/jobs" --paginate \
      --jq '.jobs[] | {name, conclusion}' > "$wf.jobs"
   jq -c --arg wf "$wf" '.[$wf] // [] | .[]' <<< "$local_results" >> "$wf.jobs"
   jq -c --arg prefix "$prefix" '.name = "\($prefix) \(.name)"' "$wf.jobs" \
      > "$wf.jsonl"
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
