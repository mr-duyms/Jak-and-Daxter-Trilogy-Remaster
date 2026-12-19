"""Sync GitHub bugs and playtest feedback into docs/PLAYTEST_FEEDBACK_LOG.md."""

from __future__ import annotations

import json
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

REPO_SLUG = "mr-duyms/Jak-and-Daxter-Trilogy-Remaster"
REPO_ROOT = Path(__file__).resolve().parents[1]
OUT_PATH = REPO_ROOT / "docs" / "PLAYTEST_FEEDBACK_LOG.md"

CATEGORY_LABELS = {
    "rendering",
    "characters",
    "textures",
    "controls",
    "audio",
    "setup",
    "triage-needed",
    "accessibility",
    "enhancement",
    "documentation",
    "help wanted",
}


def fetch_issues() -> list[dict]:
    cmd = [
        "gh",
        "issue",
        "list",
        "--repo",
        REPO_SLUG,
        "--state",
        "all",
        "--json",
        "number,title,state,author,labels,createdAt,updatedAt,url,body",
        "--limit",
        "200",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=True)
    return json.loads(res.stdout or "[]")


def infer_games(labels: list[str], title: str, body: str) -> str:
    games: list[str] = []
    lower_labels = {lbl.lower() for lbl in labels}
    if "jak1" in lower_labels:
        games.append("Jak 1")
    if "jak2" in lower_labels:
        games.append("Jak II")
    if "jak3" in lower_labels:
        games.append("Jak 3")
    if "jakx" in lower_labels:
        games.append("Jak X")
    if games:
        return ", ".join(games)

    haystack = f"{title}\n{body}".lower()
    if re.search(r"\bjak\s*1\b|sandover|precursor legacy|misty|sentinel", haystack):
        games.append("Jak 1")
    if re.search(r"\bjak\s*(ii|2)\b|haven city|praxis|mar\b", haystack):
        games.append("Jak II")
    if re.search(r"\bjak\s*3\b|spargus|wasteland|hfrag", haystack):
        games.append("Jak 3")
    if re.search(r"\bjak\s*x\b|kras\s*city|combat\s*racing|frozen\s*speedway|coastal\s*cliffs|dock[- ]?kras", haystack):
        games.append("Jak X")
    return ", ".join(games) if games else "General"


def clean_cell(text: str, max_len: int = 90) -> str:
    text = re.sub(r"\s+", " ", text).strip().replace("|", "\\|")
    if len(text) > max_len:
        return text[: max_len - 1].rstrip() + "…"
    return text


def format_row(issue: dict) -> str:
    labels = [lbl["name"] for lbl in issue.get("labels", [])]
    game = infer_games(labels, issue.get("title", ""), issue.get("body", "") or "")
    cats = [lbl for lbl in labels if lbl.lower() in CATEGORY_LABELS]
    tags_str = ", ".join(f"`{c}`" for c in cats) if cats else "—"
    title = clean_cell(issue.get("title", ""))
    reporter = f"@{issue.get('author', {}).get('login', 'unknown')}"
    updated = (issue.get("updatedAt") or issue.get("createdAt") or "")[:10]
    num = issue["number"]
    url = issue.get("url", "")
    return f"| #{num} | {game} | {tags_str} | {title} | {reporter} | {updated} | [View]({url}) |"


def build_markdown(issues: list[dict]) -> str:
    filtered: list[dict] = []
    for it in issues:
        lbls = {lbl["name"].lower() for lbl in it.get("labels", [])}
        is_tracked = "bug" in lbls or "playtest-feedback" in lbls or "enhancement" in lbls
        if "playtest-waitlist" in lbls and not is_tracked:
            continue
        if is_tracked:
            filtered.append(it)

    open_bugs: list[dict] = []
    open_feedback: list[dict] = []
    open_features: list[dict] = []
    resolved: list[dict] = []
    game_counts = {"Jak 1": 0, "Jak II": 0, "Jak 3": 0, "Jak X": 0, "General": 0}

    for it in filtered:
        lbls = {lbl["name"].lower() for lbl in it.get("labels", [])}
        game_tag = infer_games(
            [lbl["name"] for lbl in it.get("labels", [])],
            it.get("title", ""),
            it.get("body", "") or "",
        )
        matched_any = False
        for key in ("Jak 1", "Jak II", "Jak 3", "Jak X"):
            if key in game_tag:
                game_counts[key] += 1
                matched_any = True
        if not matched_any:
            game_counts["General"] += 1

        if it.get("state", "").upper() == "CLOSED":
            resolved.append(it)
        elif "bug" in lbls:
            open_bugs.append(it)
        elif "playtest-feedback" in lbls:
            open_feedback.append(it)
        else:
            open_features.append(it)

    open_bugs.sort(key=lambda x: x["number"], reverse=True)
    open_feedback.sort(key=lambda x: x["number"], reverse=True)
    open_features.sort(key=lambda x: x["number"], reverse=True)
    resolved.sort(key=lambda x: x.get("updatedAt") or "", reverse=True)

    now_utc = datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
    lines = [
        "# Playtest Bugs & Feedback Log",
        "",
        f"> **Last Synced:** {now_utc} • **Source:** `{REPO_SLUG}`",
        "",
        "## Summary",
        f"- **Open Bugs:** {len(open_bugs)}",
        f"- **Open Playtest Feedback:** {len(open_feedback)}",
        f"- **Open Feature Requests:** {len(open_features)}",
        f"- **Resolved:** {len(resolved)}",
        (
            "- **By Game:** "
            f"Jak 1 ({game_counts['Jak 1']}) • "
            f"Jak II ({game_counts['Jak II']}) • "
            f"Jak 3 ({game_counts['Jak 3']}) • "
            f"Jak X ({game_counts['Jak X']}) • "
            f"General ({game_counts['General']})"
        ),
        "",
        "## Open Bugs",
        "",
    ]

    if open_bugs:
        lines.extend([
            "| # | Game | Tags | Summary | Reporter | Updated | Link |",
            "|---|---|---|---|---|---|---|",
            *[format_row(it) for it in open_bugs],
        ])
    else:
        lines.append("_No open bug reports yet._")

    lines.extend(["", "## Open Playtest Feedback", ""])
    if open_feedback:
        lines.extend([
            "| # | Game | Tags | Summary | Reporter | Updated | Link |",
            "|---|---|---|---|---|---|---|",
            *[format_row(it) for it in open_feedback],
        ])
    else:
        lines.append("_No open feedback items yet._")

    lines.extend(["", "## Open Feature Requests", ""])
    if open_features:
        lines.extend([
            "| # | Game | Tags | Summary | Reporter | Updated | Link |",
            "|---|---|---|---|---|---|---|",
            *[format_row(it) for it in open_features],
        ])
    else:
        lines.append("_No open feature requests yet._")

    lines.extend(["", "## Recently Resolved", ""])
    if resolved:
        lines.extend([
            "| # | Game | Tags | Summary | Reporter | Updated | Link |",
            "|---|---|---|---|---|---|---|",
            *[format_row(it) for it in resolved[:20]],
        ])
    else:
        lines.append("_No resolved bug or feedback issues yet._")

    lines.extend([
        "",
        "## How Reports Flow In",
        "1. **In-game bug snapshots:** Press `F8`, `F12`, or `L3+R3` in Unreal Engine to capture `BugReports\\bug_*.png` + `.json` (coords, sublevels, continue point, controller state).",
        "2. **GitHub templates & website forms:** Testers can submit directly via **Bug Report** (`bug_report.md`), **Playtest Feedback** (`playtest_feedback.md`), **Feature Request** (`feature_request.md`), or the website Feature Request form (`#features`).",
        "3. **Discord auto-logging:** Reports posted in `#bug-reports` or `#playtest-feedback` are automatically logged as GitHub Issues by the event-driven Discord playtest bot (`tools/playtest_automation_bot.py`).",
        "4. **Refresh this file locally:** Run `python tools/sync_feedback_log.py`.",
        "",
    ])
    return "\n".join(lines)


def main() -> int:
    issues = fetch_issues()
    md = build_markdown(issues)
    OUT_PATH.write_text(md, encoding="utf-8")
    print(f"Wrote {OUT_PATH} ({len(issues)} total repo issues scanned)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
