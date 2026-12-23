#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Lists fork changes to upstream files that carry no FORK(...) marker.

Every change this fork makes to an upstream file should be marked, so that a
rebase conflict shows at a glance which side is ours. A hunk counts as marked
when one of its added lines contains "FORK(", when the line just above it
does, or when it sits between a "FORK(<feature>) begin" line and the matching
"FORK(<feature>) end" line. Files under a fork/ directory are the fork's own
and are skipped.

Usage:
  tools/fork/check_fork_markers.py [--base <commit>]

--base defaults to the merge-base of HEAD and origin/main. Exits with 1 if
any hunk is unmarked.
"""

import argparse
import re
import subprocess
import sys

HUNK_RE = re.compile(r'^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@')
MARKER = 'FORK('


def git(*args):
  return subprocess.run(['git', *args], check=True, capture_output=True,
                        text=True).stdout


def is_fork_path(path):
  return '/fork/' in '/' + path


def marked_lines(text):
  """Returns the 1-based line numbers covered by a marker or a begin/end."""
  covered = set()
  depth = 0
  for number, line in enumerate(text.splitlines(), start=1):
    has_marker = MARKER in line
    if has_marker and re.search(r'FORK\([^)]*\)\s*begin', line):
      depth += 1
    if depth or has_marker:
      covered.add(number)
    if has_marker and re.search(r'FORK\([^)]*\)\s*end', line):
      depth = max(depth - 1, 0)
  return covered


def main():
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  parser.add_argument('--base', help='upstream commit to compare against')
  args = parser.parse_args()
  base = args.base or git('merge-base', 'HEAD', 'origin/main').strip()

  diff = git('diff', '-U0', '--no-color', '--diff-filter=M', base, 'HEAD')
  problems = []
  path = None
  covered = set()
  hunk = None

  def finish(h):
    if h is None or path is None:
      return
    start, count, added = h
    if any(MARKER in line for line in added):
      return
    lines = range(start, start + count) if count else [start]
    if any(n in covered for n in lines) or (start - 1) in covered:
      return
    problems.append(f'{path}:{start}')

  for line in diff.splitlines():
    if line.startswith('diff --git '):
      finish(hunk)
      hunk = None
      path = None
    elif line.startswith('+++ '):
      name = line[4:]
      path = name[2:] if name.startswith('b/') else None
      if path and is_fork_path(path):
        path = None
      covered = marked_lines(git('show', f'HEAD:{path}')) if path else set()
    elif line.startswith('@@'):
      finish(hunk)
      match = HUNK_RE.match(line)
      count = int(match.group(2)) if match.group(2) is not None else 1
      hunk = (int(match.group(1)), count, [])
    elif hunk is not None and line.startswith('+'):
      hunk[2].append(line[1:])
  finish(hunk)

  for problem in problems:
    print(f'unmarked fork change: {problem}')
  if problems:
    print(f'{len(problems)} unmarked hunk(s). Add a FORK(<feature>) marker.')
    return 1
  print('All fork changes to upstream files are marked.')
  return 0


if __name__ == '__main__':
  sys.exit(main())
