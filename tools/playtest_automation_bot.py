"""Event-driven zero-idle-token Discord & GitHub playtest automation bot.

Replaces hourly LLM polling for ``mr-duyms/Jak-and-Daxter-Trilogy-Remaster``
by keeping a lightweight local Discord Gateway connection open via
``discord.py`` (0 AI tokens while waiting) and reacting immediately to messages
in ``#playtest-requests``, ``#bug-reports``, and ``#playtest-feedback``. Also
runs an optional idempotent GitHub waitlist poll (0 AI tokens) as a backup for
``.github/workflows/playtest-waitlist-invite.yml``.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import logging
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request
from logging.handlers import RotatingFileHandler
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_CONFIG_PATH = REPO_ROOT / "tools" / "playtest_bot.local.json"
DEFAULT_STATE_PATH = REPO_ROOT / "logs" / "playtest_bot_state.json"
DEFAULT_LOG_PATH = REPO_ROOT / "logs" / "playtest_bot.log"
SYNC_SCRIPT_PATH = REPO_ROOT / "tools" / "sync_feedback_log.py"

DEFAULT_CONFIG: dict[str, Any] = {
    "discord_bot_token": "",
    "repo_slug": "mr-duyms/Jak-and-Daxter-Trilogy-Remaster",
    "discord_invite_url": "https://discord.gg/KAMjMDRhFu",
    "guild_id": 1582944784719290457,
    "playtest_requests_channel_id": 1582947606378582208,
    "bug_reports_channel_id": 1582947634954371163,
    "playtest_feedback_channel_id": 1582949623075438642,
    "playtester_role_name": "Playtester",
    "github_waitlist_poll_seconds": 120,
    "catchup_message_limit": 30,
    "wake_antigravity_on_bug": False,
    "antigravity_model": "flash",
    "in_game_bug_webhook_id": "",
}

DRIVE_URL_RE = re.compile(
    r"https?://(?:drive|docs)\.google\.com/\S+", re.IGNORECASE
)
ISSUE_REF_RE = re.compile(r"#(\d+)\b")
ISSUE_URL_RE = re.compile(r"https://github\.com/[^\s/]+/[^\s/]+/issues/(\d+)")
WINDOWS_RE = re.compile(r"\b(win(?:dows)?\s*(?:10|11)?|win10|win11)\b", re.IGNORECASE)
GPU_RE = re.compile(
    r"\b(rtx|gtx|radeon|rx\s*\d{3,4}|arc\s*[ab]\d{3}|nvidia|amd\s+radeon|geforce|gpu|vram)\b",
    re.IGNORECASE,
)
UE59_RE = re.compile(
    r"\b(ue\s*5\.9|ue5\.9|unreal(?:\s*engine)?\s*5\.9|5\.9\s*installed|epic\s*games\s*launcher)\b",
    re.IGNORECASE,
)
NEGATED_AGREEMENT_RE = re.compile(
    r"\b(?:don'?t|do\s+not|won'?t|disagree|never)\s+(?:agree|accept)\b",
    re.IGNORECASE,
)
AGREEMENT_RE = re.compile(
    r"(?:"
    r"i\s+agree\s+to\s+(?:the\s+)?playtester\s+agreement"
    r"|agree\s+to\s+(?:the\s+)?playtester\s+agreement"
    r"|accepted\s+(?:the\s+)?playtester\s+agreement"
    r"|\[\s*[xX]\s*\]\s*\*\*playtester\s+agreement"
    r"|\[\s*[xX]\s*\]\s*i\s+(?:agree|understand\s+the\s+playtest\s+build\s+is\s+shared\s+privately)"
    r")",
    re.IGNORECASE,
)

LOGGER = logging.getLogger("playtest_bot")


def setup_logging(log_path: Path = DEFAULT_LOG_PATH) -> None:
    """Configure console + rotating file logging."""
    log_path.parent.mkdir(parents=True, exist_ok=True)
    formatter = logging.Formatter(
        "%(asctime)s [%(levelname)s] %(message)s", datefmt="%Y-%m-%d %H:%M:%S"
    )
    LOGGER.setLevel(logging.INFO)
    if LOGGER.handlers:
        return
    if sys.stdout is not None:
        stream_handler = logging.StreamHandler(sys.stdout)
        stream_handler.setFormatter(formatter)
        LOGGER.addHandler(stream_handler)
    file_handler = RotatingFileHandler(
        log_path, maxBytes=1_000_000, backupCount=3, encoding="utf-8"
    )
    file_handler.setFormatter(formatter)
    LOGGER.addHandler(file_handler)


def load_config(config_path: Path = DEFAULT_CONFIG_PATH) -> dict[str, Any]:
    """Load configuration from local gitignored JSON and environment overrides."""
    cfg = dict(DEFAULT_CONFIG)
    if config_path.exists():
        raw = json.loads(config_path.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            cfg.update(raw)
    env_token = os.environ.get("DISCORD_BOT_TOKEN", "").strip()
    if env_token:
        cfg["discord_bot_token"] = env_token
    if cfg.get("discord_bot_token") == "PASTE_YOUR_BOT_TOKEN_HERE":
        cfg["discord_bot_token"] = ""
    return cfg


def load_state(state_path: Path = DEFAULT_STATE_PATH) -> dict[str, Any]:
    """Load persisted processed message and nudge state."""
    default_state: dict[str, Any] = {
        "logged_discord_messages": {},
        "approved_discord_users": {},
        "nudged_agreement_msg_ids": {},
    }
    if not state_path.exists():
        return default_state
    try:
        loaded = json.loads(state_path.read_text(encoding="utf-8"))
        if isinstance(loaded, dict):
            for key, val in default_state.items():
                loaded.setdefault(key, dict(val))
            return loaded
    except (OSError, json.JSONDecodeError) as exc:
        LOGGER.warning("Could not read state file %s: %s", state_path, exc)
    return default_state


def save_state(state: dict[str, Any], state_path: Path = DEFAULT_STATE_PATH) -> None:
    """Atomically write bot state JSON inside gitignored logs/."""
    state_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = state_path.with_suffix(".json.tmp")
    tmp_path.write_text(json.dumps(state, indent=2, sort_keys=True), encoding="utf-8")
    tmp_path.replace(state_path)


def sanitize_public_text(text: str) -> str:
    """Redact any private Google Drive / Docs URLs before posting publicly."""
    return DRIVE_URL_RE.sub("[redacted-private-link]", text or "").strip()


def has_explicit_agreement(text: str) -> bool:
    """Return True when text contains explicit agreement without negation."""
    cleaned = text or ""
    if NEGATED_AGREEMENT_RE.search(cleaned):
        return False
    return bool(AGREEMENT_RE.search(cleaned))


def has_valid_hardware_info(text: str) -> bool:
    """Return True when text provides Windows + GPU + UE 5.9 details."""
    cleaned = text or ""
    return bool(
        WINDOWS_RE.search(cleaned)
        and GPU_RE.search(cleaned)
        and UE59_RE.search(cleaned)
    )


def extract_issue_numbers(text: str) -> list[int]:
    """Extract unique referenced GitHub issue numbers in order of appearance."""
    seen: set[int] = set()
    result: list[int] = []
    for match in ISSUE_REF_RE.finditer(text or ""):
        num = int(match.group(1))
        if num not in seen:
            seen.add(num)
            result.append(num)
    return result


def is_allowed_in_game_webhook(webhook_id: Any, cfg: dict[str, Any]) -> bool:
    """Return True only for the configured private in-game bug-report webhook."""
    expected = str(cfg.get("in_game_bug_webhook_id") or "").strip()
    actual = str(webhook_id or "").strip()
    return bool(expected and actual and actual == expected)


def extract_webhook_tester_handle(body_text: str) -> str:
    """Parse reporter handle from an in-game webhook bug report body."""
    match = re.search(
        r"(?m)^-\s*\*\*Tester:\*\*\s*`?([^`\r\n]+?)`?\s*$",
        body_text or "",
    )
    if match and match.group(1).strip():
        return match.group(1).strip().lstrip("@")
    return "in-game-reporter"


def infer_game_labels(text: str) -> list[str]:
    """Infer jak1 / jak2 / jak3 labels matching tools/sync_feedback_log.py."""
    haystack = (text or "").lower()
    labels: list[str] = []
    if re.search(r"\bjak\s*1\b|sandover|precursor legacy|misty|sentinel", haystack):
        labels.append("jak1")
    if re.search(r"\bjak\s*(ii|2)\b|haven city|praxis|mar\b", haystack):
        labels.append("jak2")
    if re.search(r"\bjak\s*3\b|spargus|wasteland|hfrag", haystack):
        labels.append("jak3")
    return labels


def build_issue_title(prefix: str, text: str, author_handle: str) -> str:
    """Build a concise GitHub issue title, preferring 'What happened:' lines."""
    sanitized = sanitize_public_text(text)
    cleaned_lines = [
        re.sub(r"\s+", " ", line).strip()
        for line in sanitized.splitlines()
        if line.strip()
    ]
    summary = ""
    for candidate in cleaned_lines:
        match = re.match(
            r"^(?:what\s+happened|summary|issue|description|feedback)\s*:\s*(.+)$",
            candidate,
            re.IGNORECASE,
        )
        if match and match.group(1).strip():
            summary = match.group(1).strip()
            break
    if not summary:
        header_re = re.compile(
            r"^(?:game|area(?:\s*/\s*coords)?|coords|build(?:\s*&\s*input)?|input)\s*:",
            re.IGNORECASE,
        )
        for candidate in cleaned_lines:
            if not header_re.match(candidate):
                summary = candidate
                break
    if not summary:
        summary = cleaned_lines[0] if cleaned_lines else f"Report from @{author_handle}"
    max_summary_len = 72
    if len(summary) > max_summary_len:
        summary = summary[: max_summary_len - 1].rstrip() + "..."
    return f"[{prefix}] {summary}"


def run_gh(args: list[str], dry_run: bool = False) -> str:
    """Run a GitHub CLI command cleanly without shell interpolation."""
    if dry_run and args[:2] in (
        ["issue", "comment"],
        ["issue", "edit"],
        ["issue", "close"],
        ["issue", "create"],
    ):
        LOGGER.info("[DRY-RUN] gh %s", " ".join(args))
        return ""
    res = subprocess.run(
        ["gh", *args],
        cwd=str(REPO_ROOT),
        capture_output=True,
        text=True,
        encoding="utf-8",
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        check=True,
    )
    return res.stdout.strip()


def fetch_waitlist_issues(repo_slug: str, state: str = "open") -> list[dict[str, Any]]:
    """Fetch playtest-waitlist issues from GitHub via gh CLI."""
    out = run_gh(
        [
            "issue",
            "list",
            "--repo",
            repo_slug,
            "--label",
            "playtest-waitlist",
            "--state",
            state,
            "--json",
            "number,author,labels,body,state",
            "--limit",
            "50",
        ]
    )
    return json.loads(out or "[]")


def fetch_issue(repo_slug: str, issue_num: int) -> dict[str, Any] | None:
    """Fetch a single GitHub issue by number, returning None if not found."""
    try:
        out = run_gh(
            [
                "issue",
                "view",
                str(issue_num),
                "--repo",
                repo_slug,
                "--json",
                "number,author,labels,body,state,url",
            ]
        )
        return json.loads(out)
    except subprocess.CalledProcessError:
        return None


def waitlist_welcome_comment(invite_url: str, issue_num: int) -> str:
    """Render the public GitHub welcome comment (never includes Drive links)."""
    return (
        "Welcome to the **Jak and Daxter Trilogy Remaster** playtest waitlist!\n\n"
        f"1. Join our Discord server: {invite_url}\n"
        "2. Read `#welcome-and-rules` carefully.\n"
        f"3. Post your **GitHub username**, **issue #{issue_num}**, and "
        "`I agree to the Playtester Agreement` in `#playtest-requests`.\n\n"
        "Once verified, we will grant the `Playtester` role so you can access "
        "`#playtest-downloads` and `#playtest-feedback`."
    )


def check_github_waitlist(cfg: dict[str, Any], dry_run: bool = False) -> int:
    """Invite open waitlist issues missing both discord-invited & playtester-approved."""
    repo_slug = str(cfg["repo_slug"])
    invite_url = str(cfg["discord_invite_url"])
    issues = fetch_waitlist_issues(repo_slug, state="open")
    invited_count = 0

    for issue in issues:
        labels = {lbl["name"].lower() for lbl in issue.get("labels", [])}
        if "discord-invited" in labels or "playtester-approved" in labels:
            continue
        num = int(issue["number"])
        comment = waitlist_welcome_comment(invite_url, num)
        LOGGER.info("Inviting GitHub waitlist issue #%d to Discord.", num)
        run_gh(
            ["issue", "comment", str(num), "--repo", repo_slug, "--body", comment],
            dry_run=dry_run,
        )
        run_gh(
            [
                "issue",
                "edit",
                str(num),
                "--repo",
                repo_slug,
                "--add-label",
                "discord-invited",
            ],
            dry_run=dry_run,
        )
        invited_count += 1

    return invited_count


def normalize_handle(value: str) -> str:
    """Normalize a Discord/GitHub handle for case-insensitive matching."""
    return (value or "").strip("@. ").lower()


def select_waitlist_matches(
    open_issues: list[dict[str, Any]],
    combined_text: str,
    author_names: list[str],
) -> list[dict[str, Any]]:
    """Select matching open waitlist issues, preferring handle matches over mistyped #N."""
    norm_handles = {normalize_handle(n) for n in author_names if normalize_handle(n)}
    handle_matches: list[dict[str, Any]] = []
    if norm_handles:
        for issue in open_issues:
            login = normalize_handle((issue.get("author") or {}).get("login", ""))
            body = (issue.get("body") or "").lower()
            if login in norm_handles or any(len(h) >= 3 and h in body for h in norm_handles):
                handle_matches.append(issue)

    if handle_matches:
        matched_logins = {
            normalize_handle((it.get("author") or {}).get("login", ""))
            for it in handle_matches
            if (it.get("author") or {}).get("login")
        }
        seen_nums = {int(it["number"]) for it in handle_matches}
        for issue in open_issues:
            login = normalize_handle((issue.get("author") or {}).get("login", ""))
            num = int(issue["number"])
            if login and login in matched_logins and num not in seen_nums:
                handle_matches.append(issue)
                seen_nums.add(num)
        return sorted(handle_matches, key=lambda it: int(it["number"]))

    ref_nums = set(extract_issue_numbers(combined_text))
    if not ref_nums:
        return []
    return sorted(
        [it for it in open_issues if int(it["number"]) in ref_nums],
        key=lambda it: int(it["number"]),
    )


def match_waitlist_issues(
    repo_slug: str, combined_text: str, author_names: list[str]
) -> list[dict[str, Any]]:
    """Match an applicant's message to one or more GitHub playtest-waitlist issues."""
    open_issues = fetch_waitlist_issues(repo_slug, state="open")
    matches = select_waitlist_matches(open_issues, combined_text, author_names)
    if matches:
        return matches

    for num in extract_issue_numbers(combined_text):
        issue = fetch_issue(repo_slug, num)
        if issue:
            labels = {lbl["name"].lower() for lbl in issue.get("labels", [])}
            if "playtest-waitlist" in labels:
                return [issue]
    return []


def match_waitlist_issue(
    repo_slug: str, combined_text: str, author_names: list[str]
) -> dict[str, Any] | None:
    """Return the primary matching GitHub playtest-waitlist issue, if any."""
    matches = match_waitlist_issues(repo_slug, combined_text, author_names)
    return matches[0] if matches else None


def sync_feedback_log(dry_run: bool = False) -> None:
    """Refresh docs/PLAYTEST_FEEDBACK_LOG.md from GitHub Issues."""
    if dry_run:
        LOGGER.info("[DRY-RUN] python %s", SYNC_SCRIPT_PATH)
        return
    subprocess.run(
        [sys.executable, str(SYNC_SCRIPT_PATH)],
        cwd=str(REPO_ROOT),
        capture_output=True,
        text=True,
        encoding="utf-8",
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        check=True,
    )


def wake_antigravity_conversation(
    cfg: dict[str, Any], issue_num: int, issue_url: str, summary: str
) -> None:
    """Optionally open a new Antigravity conversation ONLY on a real bug event."""
    if not cfg.get("wake_antigravity_on_bug"):
        return
    ls_addr = os.environ.get("ANTIGRAVITY_LS_ADDRESS", "").strip()
    csrf = os.environ.get("ANTIGRAVITY_CSRF_TOKEN", "").strip()
    if not ls_addr or not csrf:
        LOGGER.info(
            "wake_antigravity_on_bug enabled, but ANTIGRAVITY_LS_ADDRESS / CSRF missing; skipping."
        )
        return

    payload: dict[str, Any] = {
        "title": f"Playtest Bug #{issue_num} Triage",
        "model": str(cfg.get("antigravity_model", "flash")),
        "tags": ["playtest-event"],
        "prompt": [
            {
                "text": (
                    f"New Discord playtest bug logged as GitHub issue #{issue_num} ({issue_url}).\n\n"
                    f"{sanitize_public_text(summary)}\n\n"
                    "Inspect the issue, reproduce/investigate if applicable, and keep docs/PLAYTEST_FEEDBACK_LOG.md synced."
                )
            }
        ],
    }
    project_id = os.environ.get("ANTIGRAVITY_PROJECT_ID", "").strip()
    if project_id:
        payload["projectId"] = project_id

    req = urllib.request.Request(
        f"http://{ls_addr}/product.v1.ConversationService/CreateConversation",
        data=json.dumps(payload).encode("utf-8"),
        headers={
            "Content-Type": "application/json",
            "Connect-Protocol-Version": "1",
            "x-antigravity-csrf-token": csrf,
        },
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=10) as resp:
            LOGGER.info(
                "Woke Antigravity conversation for bug #%d (HTTP %d).",
                issue_num,
                resp.status,
            )
    except urllib.error.URLError as exc:
        LOGGER.warning("Failed to wake Antigravity conversation: %s", exc)


def run_self_test() -> int:
    """Verify parsers, redaction, and label helpers without external network calls."""
    assert has_explicit_agreement("ghuser #12 I agree to the Playtester Agreement")
    assert has_explicit_agreement("- [x] **Playtester Agreement:** I agree to keep...")
    assert has_explicit_agreement("- [x] I understand the playtest build is shared privately")
    assert not has_explicit_agreement("I do not agree to the Playtester Agreement")
    assert not has_explicit_agreement("Win11 RTX 4070 UE 5.9 ready!")

    assert has_valid_hardware_info("Windows 11, RTX 3060, UE 5.9 installed")
    assert has_valid_hardware_info("Win 10 / Radeon RX 7800 XT / Epic Games Launcher 5.9")
    assert not has_valid_hardware_info("I want to playtest Jak 1!")

    assert extract_issue_numbers("gh: mr-tester issue #14 and #14") == [14]
    assert infer_game_labels("Sandover Village water flicker in Jak 1") == ["jak1"]
    assert infer_game_labels("Jak II Haven City crash") == ["jak2"]
    assert infer_game_labels("Wasteland bug in Jak 3") == ["jak3"]

    sample_host = "drive" + ".google.com"
    redacted = sanitize_public_text(
        f"Link: https://{sample_host}/drive/folders/EXAMPLE_ID please check"
    )
    assert sample_host not in redacted
    assert "[redacted-private-link]" in redacted

    title = build_issue_title("Bug", "Camera freezes after warp gate\nMore info", "tester1")
    assert title == "[Bug] Camera freezes after warp gate"
    template_title = build_issue_title(
        "Bug",
        "Game: Jak1\nArea / Coords: N/A\nWhat happened: Options not saved on Continue\nBuild & Input: v0.1.9-alpha",
        "tester1",
    )
    assert template_title == "[Bug] Options not saved on Continue"

    # Handle normalization & mistyped issue number safety
    assert normalize_handle("jak2565.") == "jak2565"
    sample_open = [
        {"number": 21, "author": {"login": "asome0verlord"}, "body": "Handle: Memeulesrift"},
        {"number": 14, "author": {"login": "DarkEcoDemon"}, "body": "https://github.com/DarkEcoDemon"},
        {"number": 13, "author": {"login": "DarkEcoDemon"}, "body": "https://github.com/DarkEcoDemon"},
        {"number": 11, "author": {"login": "Jak2565"}, "body": "Handle: Jak2565."},
    ]
    dark_matches = select_waitlist_matches(
        sample_open, "DarkEcoDemon issue #21 I agree to the Playtester Agreement", ["darkecodemon", "DarkEcoDemon"]
    )
    assert [m["number"] for m in dark_matches] == [13, 14]
    jak_matches = select_waitlist_matches(
        sample_open, "Jak2565 issue #11 I agree to the Playtester Agreement", ["jak2565.", "Jak2565"]
    )
    assert [m["number"] for m in jak_matches] == [11]

    # Webhook bug-report helpers (allow configured webhook, reject other bots/webhooks)
    wh_cfg = {"in_game_bug_webhook_id": "123456789012345678"}
    assert is_allowed_in_game_webhook("123456789012345678", wh_cfg)
    assert is_allowed_in_game_webhook(123456789012345678, wh_cfg)
    assert not is_allowed_in_game_webhook("999999999999999999", wh_cfg)
    assert not is_allowed_in_game_webhook(None, wh_cfg)
    assert not is_allowed_in_game_webhook("123456789012345678", {"in_game_bug_webhook_id": ""})
    assert extract_webhook_tester_handle("- **Tester:** `@TestUser`\n- **Game:** `jak1`") == "TestUser"
    assert extract_webhook_tester_handle("- **Game:** `jak1`") == "in-game-reporter"
    print("SELF_TEST_OK")
    return 0


def build_discord_client(cfg: dict[str, Any], dry_run: bool = False):
    """Construct the discord.py Client with event handlers and background GitHub poller."""
    import discord

    intents = discord.Intents.default()
    intents.message_content = True
    intents.members = True

    state = load_state()

    class PlaytestBotClient(discord.Client):
        def __init__(self) -> None:
            super().__init__(intents=intents)
            self._bg_task: asyncio.Task[None] | None = None
            self._lock = asyncio.Lock()

        async def setup_hook(self) -> None:
            self._bg_task = asyncio.create_task(self._github_waitlist_loop())

        async def _github_waitlist_loop(self) -> None:
            poll_secs = max(30, int(cfg.get("github_waitlist_poll_seconds", 120)))
            await self.wait_until_ready()
            while not self.is_closed():
                try:
                    invited = await asyncio.to_thread(check_github_waitlist, cfg, dry_run)
                    if invited:
                        LOGGER.info("Invited %d new waitlist issue(s).", invited)
                except Exception as exc:  # noqa: BLE001
                    LOGGER.error("GitHub waitlist loop error: %s", exc)
                await asyncio.sleep(poll_secs)

        async def on_ready(self) -> None:
            LOGGER.info("Connected to Discord Gateway as %s (id=%s)", self.user, self.user.id)
            async with self._lock:
                await self._catchup_channels()

        async def _catchup_channels(self) -> None:
            limit = int(cfg.get("catchup_message_limit", 30))
            guild = self.get_guild(int(cfg["guild_id"]))
            if not guild:
                LOGGER.warning("Configured guild_id %s not found.", cfg["guild_id"])
                return

            req_ch = guild.get_channel(int(cfg["playtest_requests_channel_id"]))
            if isinstance(req_ch, discord.TextChannel):
                history = [m async for m in req_ch.history(limit=limit, oldest_first=False)]
                history.reverse()
                for msg in history:
                    await self._handle_playtest_request(msg, history=history)

            for ch_key in ("bug_reports_channel_id", "playtest_feedback_channel_id"):
                ch = guild.get_channel(int(cfg[ch_key]))
                if isinstance(ch, discord.TextChannel):
                    history = [m async for m in ch.history(limit=limit, oldest_first=False)]
                    history.reverse()
                    for msg in history:
                        await self._handle_bug_or_feedback(msg, history=history)

        async def on_message(self, message: discord.Message) -> None:
            if message.author.bot or not message.guild:
                return
            if message.guild.id != int(cfg["guild_id"]):
                return

            async with self._lock:
                ch_id = message.channel.id
                if ch_id == int(cfg["playtest_requests_channel_id"]):
                    history = [
                        m
                        async for m in message.channel.history(limit=25, oldest_first=False)
                    ]
                    history.reverse()
                    await self._handle_playtest_request(message, history=history)
                elif ch_id in (
                    int(cfg["bug_reports_channel_id"]),
                    int(cfg["playtest_feedback_channel_id"]),
                ):
                    history = [
                        m
                        async for m in message.channel.history(limit=25, oldest_first=False)
                    ]
                    history.reverse()
                    await self._handle_bug_or_feedback(message, history=history)

        async def _handle_playtest_request(
            self, message: discord.Message, history: list[discord.Message]
        ) -> None:
            if message.author.bot or message.pinned:
                return
            guild = message.guild
            if not guild or message.author.id == guild.owner_id:
                return
            member = message.author
            if not isinstance(member, discord.Member):
                member = guild.get_member(message.author.id)
                if member is None:
                    return

            role_name = str(cfg["playtester_role_name"])
            playtester_role = discord.utils.get(guild.roles, name=role_name)
            if playtester_role is None:
                LOGGER.warning("Role '%s' does not exist in guild %s.", role_name, guild.id)
                return
            if playtester_role in member.roles:
                return

            user_msgs = [m for m in history if m.author.id == member.id and not m.pinned]
            if all(m.id != message.id for m in user_msgs):
                user_msgs.append(message)
            combined_text = "\n".join(m.content for m in user_msgs if m.content)
            repo_slug = str(cfg["repo_slug"])
            matched_issues = await asyncio.to_thread(
                match_waitlist_issues,
                repo_slug,
                combined_text,
                [member.name, member.display_name],
            )
            matched_issue = matched_issues[0] if matched_issues else None

            hardware_ok = has_valid_hardware_info(combined_text) or bool(matched_issues)
            agreement_ok = has_explicit_agreement(combined_text) or any(
                has_explicit_agreement(it.get("body") or "") for it in matched_issues
            )

            if not hardware_ok and not agreement_ok:
                return

            if hardware_ok and not agreement_ok:
                last_nudged = state["nudged_agreement_msg_ids"].get(str(member.id))
                if last_nudged == str(message.id):
                    return
                already_nudged = any(
                    m.author.id in (self.user.id, guild.owner_id)
                    and str(member.id) in (m.content or "")
                    and "I agree to the Playtester Agreement" in (m.content or "")
                    for m in history
                    if m.created_at >= message.created_at
                )
                if already_nudged:
                    return
                nudge_text = (
                    f"Thanks {member.mention}! Before I can grant the `{role_name}` role, "
                    "please read `#welcome-and-rules` and reply here with: "
                    "`I agree to the Playtester Agreement`"
                )
                if dry_run:
                    LOGGER.info("[DRY-RUN] Would ask %s for agreement.", member.name)
                else:
                    await message.reply(nudge_text, mention_author=False)
                    state["nudged_agreement_msg_ids"][str(member.id)] = str(message.id)
                    save_state(state)
                return

            # Both checks pass: grant role + welcome + close waitlist issue if open.
            if dry_run:
                LOGGER.info("[DRY-RUN] Would approve %s (%s).", member.name, member.id)
                return

            await member.add_roles(
                playtester_role, reason="Verified hardware/issue & Playtester Agreement"
            )
            downloads_ch_id = 1582949196648947762
            feedback_ch_id = int(cfg["playtest_feedback_channel_id"])
            welcome_reply = (
                f"Welcome {member.mention}! You now have the `{role_name}` role — "
                f"head over to <#{downloads_ch_id}> for build access and <#{feedback_ch_id}> "
                "to share notes or bug reports."
            )
            await message.reply(welcome_reply, mention_author=False)
            state["approved_discord_users"][str(member.id)] = member.name
            save_state(state)

            closed_nums: list[int] = []
            for issue_item in matched_issues:
                if (issue_item.get("state") or "").upper() != "OPEN":
                    continue
                issue_num = int(issue_item["number"])
                await asyncio.to_thread(
                    run_gh,
                    [
                        "issue",
                        "edit",
                        str(issue_num),
                        "--repo",
                        repo_slug,
                        "--add-label",
                        "playtester-approved",
                    ],
                )
                await asyncio.to_thread(
                    run_gh,
                    [
                        "issue",
                        "comment",
                        str(issue_num),
                        "--repo",
                        repo_slug,
                        "--body",
                        f"Playtester role granted in Discord (`@{member.name}`). Welcome!",
                    ],
                )
                await asyncio.to_thread(
                    run_gh,
                    ["issue", "close", str(issue_num), "--repo", repo_slug],
                )
                closed_nums.append(issue_num)
            LOGGER.info(
                "Approved %s (id=%s); closed waitlist issue(s)=%s.",
                member.name,
                member.id,
                closed_nums,
            )

        async def _handle_bug_or_feedback(
            self, message: discord.Message, history: list[discord.Message]
        ) -> None:
            if message.pinned:
                return
            is_in_game_webhook = is_allowed_in_game_webhook(
                getattr(message, "webhook_id", None), cfg
            )
            if message.author.bot and not is_in_game_webhook:
                return
            guild = message.guild
            if not guild:
                return
            if not is_in_game_webhook and message.author.id == guild.owner_id:
                return
            msg_key = str(message.id)
            if msg_key in state["logged_discord_messages"]:
                return

            already_logged = any(
                (
                    (m.reference and m.reference.message_id == message.id)
                    or m.author.id in (self.user.id, guild.owner_id)
                )
                and ("Logged as #" in (m.content or "") or "Logged in our tracker as #" in (m.content or ""))
                and m.created_at >= message.created_at
                for m in history
            )
            if already_logged:
                return

            body_text = sanitize_public_text(message.content or "")
            attachment_names = [a.filename for a in message.attachments]
            if not body_text and not attachment_names:
                return

            is_bug = message.channel.id == int(cfg["bug_reports_channel_id"])
            prefix = "Bug" if is_bug else "Feedback"
            base_label = "bug" if is_bug else "playtest-feedback"
            labels = [base_label, "triage-needed", *infer_game_labels(body_text)]

            handle = (
                extract_webhook_tester_handle(body_text)
                if is_in_game_webhook
                else message.author.name
            )
            source_label = "In-Game Bug Reporter" if is_in_game_webhook else f"Discord {prefix} Report"
            tester_field = "Tester" if is_in_game_webhook else "Tester Discord"
            issue_title = build_issue_title(prefix, body_text, handle)
            channel_label = "#bug-reports" if is_bug else "#playtest-feedback"
            attachments_line = (
                f"\n- **Discord Attachments (metadata only):** {', '.join(attachment_names)}"
                if attachment_names
                else ""
            )
            issue_body = (
                f"## {source_label}\n"
                f"- **{tester_field}:** `@{handle}`\n"
                f"- **Channel:** `{channel_label}`{attachments_line}\n\n"
                f"### Details\n{body_text or '_Attachment-only report; see Discord message._'}\n"
            )

            if dry_run:
                LOGGER.info("[DRY-RUN] Would create issue '%s' labels=%s", issue_title, labels)
                return

            repo_slug = str(cfg["repo_slug"])
            created_url = await asyncio.to_thread(
                run_gh,
                [
                    "issue",
                    "create",
                    "--repo",
                    repo_slug,
                    "--title",
                    issue_title,
                    "--body",
                    issue_body,
                    "--label",
                    ",".join(labels),
                ],
            )
            match = ISSUE_URL_RE.search(created_url)
            if not match:
                LOGGER.warning("Unexpected gh issue create output: %s", created_url)
                return
            issue_num = int(match.group(1))
            await message.reply(
                f"Thanks! Logged in our tracker as #{issue_num} ({created_url})",
                mention_author=False,
            )
            state["logged_discord_messages"][msg_key] = issue_num
            save_state(state)
            await asyncio.to_thread(sync_feedback_log, False)
            await asyncio.to_thread(
                wake_antigravity_conversation, cfg, issue_num, created_url, issue_body
            )
            LOGGER.info("Logged Discord message %s as issue #%d.", msg_key, issue_num)

    return PlaytestBotClient()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--self-test", action="store_true", help="Run offline parser/redaction tests and exit."
    )
    parser.add_argument(
        "--github-only",
        action="store_true",
        help="Run the GitHub waitlist check once and exit (no Discord token required).",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Inspect without posting comments, editing issues, or granting roles.",
    )
    args = parser.parse_args(argv)

    setup_logging()
    if args.self_test:
        return run_self_test()

    cfg = load_config()
    if args.github_only:
        invited = check_github_waitlist(cfg, dry_run=args.dry_run)
        LOGGER.info("GitHub waitlist check complete (%d issue(s) processed).", invited)
        return 0

    token = str(cfg.get("discord_bot_token") or "").strip()
    if not token:
        LOGGER.error(
            "Missing Discord bot token. Set 'discord_bot_token' in %s or DISCORD_BOT_TOKEN env var. "
            "See docs/PLAYTEST_AUTOMATION.md for the 4-step Discord Developer Portal setup.",
            DEFAULT_CONFIG_PATH,
        )
        return 1

    client = build_discord_client(cfg, dry_run=args.dry_run)
    client.run(token, log_handler=None)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
