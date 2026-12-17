# Event-Driven Playtest Automation (Zero Idle Tokens)

Instead of polling Discord and GitHub with an AI agent every hour, playtest onboarding and bug/feedback logging run purely on real events with **zero idle LLM token usage**:

1. **GitHub Actions (`.github/workflows/playtest-waitlist-invite.yml`):**
   - Triggers immediately when an issue is opened or labeled `playtest-waitlist`.
   - Posts the permanent Discord invite (`https://discord.gg/KAMjMDRhFu`), onboarding instructions (`#welcome-and-rules` + `#playtest-requests`), and applies the `discord-invited` label in GitHub's cloud.
   - Never posts any Google Drive links.
2. **Event-Driven Discord Bot (`tools/playtest_automation_bot.py`):**
   - Uses `discord.py` over Discord's real-time Gateway (`wss://`) — sits completely idle at **0 AI tokens** until a message arrives.
   - On `#playtest-requests`: checks hardware/UE 5.9 info (or matched GitHub waitlist issue) **and** explicit confirmation of the Playtester Agreement, grants the `Playtester` role, welcomes them to `#playtest-downloads` / `#playtest-feedback`, and closes/labels their GitHub waitlist issue.
   - On `#bug-reports` and `#playtest-feedback`: files a structured GitHub Issue (with `jak1`/`jak2`/`jak3` labels), replies `Thanks! Logged in our tracker as #<N> (<url>)`, and runs `tools/sync_feedback_log.py`.
   - Runs a lightweight 0-token background GitHub waitlist backup poll every 120s and stores state/logs strictly in gitignored `logs/`.

---

## 4-Step Discord Bot Setup

1. Open the **Discord Developer Portal** (`https://discord.com/developers/applications`) -> **New Application** -> name it e.g. `Jak Playtest Bot`.
2. Go to the **Bot** tab:
   - Under **Privileged Gateway Intents**, enable BOTH **Server Members Intent** and **Message Content Intent**.
   - Click **Reset Token** and copy the token.
3. Paste the token into your gitignored local config `tools/playtest_bot.local.json`:
   ```json
   {
     "discord_bot_token": "YOUR_TOKEN_HERE",
     "wake_antigravity_on_bug": false
   }
   ```
   *(Set `"wake_antigravity_on_bug": true` only if you also want new Discord bug reports to open a new local Antigravity conversation automatically via `ConversationService`.)*
4. Go to **OAuth2 -> URL Generator**:
   - Check **`bot`**.
   - Under **Bot Permissions**, check: `Manage Roles`, `View Channels`, `Send Messages`, `Read Message History`.
   - Open the generated URL to invite the bot to the **Jak and Daxter Trilogy Remaster** Discord server (`1582944784719290457`).
   - **Important:** In Discord **Server Settings -> Roles**, drag the bot's role **above** the `Playtester` role so Discord allows it to assign `Playtester`.

---

## Running Locally

- **Test offline parsers:**
  ```powershell
  python tools\playtest_automation_bot.py --self-test
  ```
- **Run live interactively:**
  Double-click `tools\run_playtest_bot.cmd` (or run `python tools\playtest_automation_bot.py`).
- **Auto-start at Windows logon (optional):**
  ```powershell
  .\tools\register_playtest_bot_task.ps1
  ```
  *(Pass `-Unregister` to remove the scheduled task.)*

---

## Pushing the GitHub Actions Workflow

GitHub requires the `workflow` OAuth scope to push files under `.github/workflows/`. If `git push origin main` refuses workflow changes:

```powershell
gh auth refresh -s workflow
git push origin main
```
