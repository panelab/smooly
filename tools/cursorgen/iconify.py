"""Icons for cursorgen's icon themes, from the Iconify API (https://iconify.design).

Icons are fetched once and kept in tools/cursorgen/icons/<prefix>.json together with the
set's licence and author, so later builds (and CI) work offline and the credit travels
with the art. Delete a file to fetch that set again.
"""
from __future__ import annotations

import json
import os
import urllib.parse
import urllib.request

API = "https://api.iconify.design"
CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")


def _get(url: str):
    req = urllib.request.Request(url, headers={"User-Agent": "cursorgen (smooly build tool)"})
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.load(r)


def _load(prefix: str) -> dict:
    path = os.path.join(CACHE, prefix + ".json")
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    return {"prefix": prefix, "icons": {}}


def _save(data: dict):
    os.makedirs(CACHE, exist_ok=True)
    with open(os.path.join(CACHE, data["prefix"] + ".json"), "w", encoding="utf-8") as fh:
        json.dump(data, fh, indent=1, sort_keys=True)
        fh.write("\n")


def ensure(names):
    """Make sure every "prefix:name" in `names` is cached (one request per set)."""
    by_set = {}
    for n in names:
        p, i = n.split(":", 1)
        by_set.setdefault(p, set()).add(i)
    for prefix, want in by_set.items():
        data = _load(prefix)
        missing = sorted(want - set(data["icons"]))
        if not missing and "license" in data:
            continue
        if "license" not in data:
            info = _get(f"{API}/collections?prefixes={prefix}").get(prefix, {})
            data["name"] = info.get("name", prefix)
            data["license"] = info.get("license", {})
            data["author"] = info.get("author", {})
        if missing:
            got = _get(f"{API}/{prefix}.json?icons=" + urllib.parse.quote(",".join(missing)))
            dw, dh = got.get("width", 16), got.get("height", 16)
            for name, icon in got.get("icons", {}).items():
                data["icons"][name] = {"body": icon["body"],
                                       "width": icon.get("width", dw), "height": icon.get("height", dh)}
            for alias, a in got.get("aliases", {}).items():   # an alias renders its parent
                parent = got.get("icons", {}).get(a.get("parent"))
                if parent:
                    data["icons"][alias] = {"body": parent["body"],
                                            "width": parent.get("width", dw), "height": parent.get("height", dh)}
            still = [m for m in missing if m not in data["icons"]]
            if still:
                raise SystemExit(f"iconify: {prefix} has no {', '.join(still)}")
        _save(data)


def icon(name: str) -> dict:
    """{"body", "width", "height"} for "prefix:name" (ensure() it first)."""
    prefix, i = name.split(":", 1)
    return _load(prefix)["icons"][i]


def credit(prefix: str) -> str:
    d = _load(prefix)
    lic = d.get("license", {})
    return (f'{d.get("name", prefix)} by {d.get("author", {}).get("name", "?")}, '
            f'{lic.get("title", "?")} ({d.get("author", {}).get("url", "")})')
