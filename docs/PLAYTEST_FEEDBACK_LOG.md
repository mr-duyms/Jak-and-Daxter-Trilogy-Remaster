# Playtest Bugs & Feedback Log

> **Last Synced:** 2026-12-25 09:42 UTC • **Source:** `mr-duyms/Jak-and-Daxter-Trilogy-Remaster`

## Summary
- **Open Bugs:** 1
- **Open Playtest Feedback:** 0
- **Open Feature Requests:** 1
- **Resolved:** 5
- **By Game:** Jak 1 (2) • Jak II (1) • Jak 3 (1) • Jak X (1) • General (4)

## Open Bugs

| # | Game | Tags | Summary | Reporter | Updated | Link |
|---|---|---|---|---|---|---|
| #31 | Jak II, Jak 3, Jak X | `setup` | [Bug][Setup] Standalone Jak 2 / Jak 3 / Jak X chapter packs still show 'DOWNLOAD CHAPTER… | @mr-duyms | 2026-12-25 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/31) |

## Open Playtest Feedback

_No open feedback items yet._

## Open Feature Requests

| # | Game | Tags | Summary | Reporter | Updated | Link |
|---|---|---|---|---|---|---|
| #18 | General | `enhancement`, `setup`, `triage-needed` | [Setup] Windows 11 Smart App Control blocks unsigned alpha binaries (UnrealEditor-JakBrid… | @mr-duyms | 2026-12-17 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/18) |

## Recently Resolved

| # | Game | Tags | Summary | Reporter | Updated | Link |
|---|---|---|---|---|---|---|
| #26 | Jak 1 | `controls`, `triage-needed` | [Bug] Jak 1: Game/Graphic/Sound Options not remembered when using Continue | @mr-duyms | 2026-12-20 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/26) |
| #28 | Jak 1 | `triage-needed` | [Bug] Character Gol is T posing during the cutscene. Other characters are fin... | @mr-duyms | 2026-12-20 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/28) |
| #25 | General | `setup` | [Setup] Setup.ps1 crashes with 'fatal: not a git repository' when extracted from GitHub Z… | @mr-duyms | 2026-12-19 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/25) |
| #17 | General | `setup`, `triage-needed` | [Setup] Setup.ps1 fails on PowerShell 5.1 stderr, UTF-16 patch file, and forces Git/VS/NA… | @mr-duyms | 2026-12-17 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/17) |
| #16 | General | `setup`, `triage-needed` | [Setup/Launch] Stuck on "JakBridge: Starting headless OpenGOAL 60Hz simulation & audio...… | @mr-duyms | 2026-12-17 | [View](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/16) |

## How Reports Flow In
1. **In-game bug snapshots:** Press `F8`, `F12`, or `L3+R3` in Unreal Engine to capture `BugReports\bug_*.png` + `.json` (coords, sublevels, continue point, controller state).
2. **GitHub templates & website forms:** Testers can submit directly via **Bug Report** (`bug_report.md`), **Playtest Feedback** (`playtest_feedback.md`), **Feature Request** (`feature_request.md`), or the website Feature Request form (`#features`).
3. **Discord auto-logging:** Reports posted in `#bug-reports` or `#playtest-feedback` are automatically logged as GitHub Issues by the event-driven Discord playtest bot (`tools/playtest_automation_bot.py`).
4. **Refresh this file locally:** Run `python tools/sync_feedback_log.py`.
