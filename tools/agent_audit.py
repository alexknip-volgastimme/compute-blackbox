"""Check repository guidance; optionally list evidence for maintenance review."""

import argparse
import hashlib
import json
import re
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def audit():
    skills = sorted(ROOT.glob(".agents/skills/*/SKILL.md"))
    guides = [ROOT / "AGENTS.md", ROOT / "docs/ENGINEERING.md", ROOT / "docs/DSP-INDEX.md", *skills]
    errors = []
    for page in guides:
        text = page.read_text()
        if page.name == "SKILL.md":
            meta = re.match(r"---\nname: ([^\n]+)\ndescription: (.+?)\n---\n", text)
            if not meta or meta[1] != page.parent.name:
                errors.append(f"{page}: missing or inconsistent skill metadata")
        for ref in re.findall(r"\]\(([^ )]+)\)", text):
            path = ref.partition("#")[0]
            if path and "://" not in path and not (page.parent / path).exists():
                errors.append(f"{page.relative_to(ROOT)}: repair link {ref}")
    return errors


def recommendations():
    text = "\n".join(
        p.read_text()
        for p in [
            ROOT / "Makefile",
            *ROOT.glob(".github/workflows/*.yml"),
            *ROOT.glob("docs/*.md"),
            *ROOT.glob("tools/agent_*.py"),
        ]
    )
    print("Review candidates (text search; computed entry points may exist):")
    for test in sorted((ROOT / "tests").iterdir()):
        if test.suffix in (".py", ".mjs") and test.stem not in text:
            print(f"  Trace callers or document a reproducible invocation for tests/{test.name}")
    print("Workflow triggers and permissions:")
    for flow in sorted(ROOT.glob(".github/workflows/*.yml")):
        body = flow.read_text()
        if "contents: write" in body:
            print(f"  Keep PR verification independent of the publishing steps in {flow.name}")
    identical = defaultdict(list)
    for path in sorted((ROOT / "modules").rglob("*")):
        if path.suffix in (".c", ".h"):
            identical[hashlib.sha256(path.read_bytes()).digest()].append(path.relative_to(ROOT))
    for paths in identical.values():
        if len(paths) > 1:
            print("  Review identical DSP sources for intentional independence:", *paths)
    catalog = json.loads((ROOT / "web/modules/catalog.json").read_bytes())["modules"]
    measured = [row for row in catalog if "stateBytes" in row]
    for row in sorted(measured, key=lambda r: r["stateBytes"], reverse=True)[:3]:
        print(
            f"  Profile live instances of {row['name']} before optimizing: {row['stateBytes']} declared state bytes each"
        )
    for report in sorted(ROOT.glob("build/agent-checks/*/resources.json")):
        for component, delta in json.loads(report.read_bytes())["delta"].items():
            growth = {k: v for k, v in delta.items() if (v < 0 if k == "flashFreeBytes" else v > 0)}
            if growth:
                print(
                    f"  Review static cost change for {component} in {report.relative_to(ROOT)}: {growth}"
                )
    for report in sorted(ROOT.glob("build/agent-checks/*/**/head/report.json")):
        base = report.parents[1] / "base/report.json"
        if base.is_file():
            print(
                "  Inspect paired CPU load, latency, faults and slack:",
                base.relative_to(ROOT),
                report.relative_to(ROOT),
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", action="store_true")
    args = parser.parse_args()
    errors = audit()
    if args.report:
        recommendations()
    if errors:
        raise SystemExit("\n".join(errors))
    print("PASS skill metadata and engineering index links")
