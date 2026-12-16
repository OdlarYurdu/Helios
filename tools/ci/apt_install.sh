#!/usr/bin/env bash
# Install apt packages on a CI runner without failing because of a
# third-party repository.
#
#   tools/ci/apt_install.sh PACKAGE...
#
# The GitHub runner images list extra repositories (Microsoft and others).
# When one of them answers 403 or times out, `apt-get update` exits non-zero
# although the Ubuntu indexes were refreshed, and `apt-get update && apt-get
# install` then never ran the install: the sanitizers job of PR #79 (16 Dec
# 2026) failed that way, with no Qt and nothing tested. Here a failed update
# is a warning only; the install is retried, and its result decides the step.
set -u

if [ "$#" -eq 0 ]; then
  echo "usage: $0 PACKAGE..." >&2
  exit 2
fi

apt=(sudo apt-get -o Acquire::Retries=3 -o DPkg::Lock::Timeout=120)

for try in 1 2 3; do
  if "${apt[@]}" update; then
    break
  fi
  echo "::warning::apt-get update failed (try $try of 3): a repository did not answer; the install goes on with the indexes that did"
  if [ "$try" -lt 3 ]; then sleep $((try * 5)); fi
done

for try in 1 2 3; do
  if "${apt[@]}" install -y "$@"; then
    exit 0
  fi
  echo "apt-get install failed (try $try of 3)" >&2
  if [ "$try" -lt 3 ]; then
    sleep $((try * 15))
    "${apt[@]}" update || true
  fi
done

echo "::error::apt-get install $* failed 3 times"
exit 1
