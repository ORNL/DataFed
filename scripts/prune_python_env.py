#!/usr/bin/env python3
"""Print the distributions in this environment that the given ones do not need.

Run it with the environment's own interpreter, e.g.

    venv/bin/python prune_python_env.py globus-sdk \
        | xargs -r venv/bin/python -m pip uninstall -y

It works offline from installed metadata. Requirements of extras are skipped;
environment markers are ignored, which can only keep more than needed. pip is
never listed, so it can be uninstalled last.
"""

import importlib.metadata as metadata
import re
import sys


def normalize(name):
    return re.sub(r"[-_.]+", "-", name).lower()


def closure(roots):
    keep, todo = set(), [normalize(r) for r in roots]
    while todo:
        name = todo.pop()
        if name in keep:
            continue
        dist = next(iter(metadata.distributions(name=name)), None)
        if dist is None:
            continue
        keep.add(name)
        for req in dist.requires or []:
            if "extra ==" not in req:
                todo.append(normalize(re.match(r"[A-Za-z0-9._-]+", req).group()))
    return keep


def main(roots):
    if not roots:
        sys.exit("usage: prune_python_env.py DIST [DIST ...]")
    installed = {normalize(d.metadata["Name"]) for d in metadata.distributions()}
    missing = {normalize(r) for r in roots} - installed
    if missing:
        sys.exit("not installed: " + ", ".join(sorted(missing)))
    for name in sorted(installed - closure(roots) - {"pip"}):
        print(name)


if __name__ == "__main__":
    main(sys.argv[1:])
