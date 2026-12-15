# GITHUB_RELEASE_LOG.md

Log for the GitHub release prep job (brief: docs/GITHUB_RELEASE_BRIEF.md). Stage 1 only.

## 2026-12-15 — Stage 1 started
- Read brief and README_DRAFT. Root had no git repo. git 2.56.1, git-lfs 3.8.1 available.
- Exported OpenGOAL changes read-only from opengoal\ (git diff, untracked bridge files copied) into patches\opengoal-ue-bridge.patch and patches\opengoal-ue-bridge-files\. In those NEW copies only, replaced two personal paths: CMake include dir -> "${CMAKE_SOURCE_DIR}/../../Shared"; joint dump dir -> env JAK_JOINT_DUMP_DIR or ./joint_dumps. Joshua's opengoal\ untouched.
- git init -b main at repo root (new .git only). Added submodule external/opengoal (https://github.com/open-goal/jak-project.git) pinned to acf0c39262c03b9df5f4e2b7ff377c593cd2ae88. `git apply --check` of the patch on the clean submodule: see next line.
- 20:42 Re-read brief: HARD RULE added (only add new files; never edit existing). Nothing existing has been edited so far.
- `git apply --check ../../patches/opengoal-ue-bridge.patch` on clean external/opengoal @ acf0c392: PASSES. Submodule LICENSE (ISC) present and untouched.
- ~21:25 NOTICED: CustomWater/, FluidForge/, WaterPhysics/ now sit at the repo root (mtime 21:01) and JakHybridUE/Plugins/ holds only JakBridge (mtime 21:14). A new Marketing/ folder of screenshots appeared (21:17-21:23). NOT done by this job — left exactly as found. All four are gitignored.
- Created .gitignore (brief section 5 + the root plugin folders + Marketing/ + a "TEMPORARY Stage 1 hold" list of existing files that contain personal paths or a generated token; see report).
- Created patches\ (above), Setup.ps1, Setup.cmd, Play.cmd, README.md (from docs\README_DRAFT.md), LICENSE (MIT + scope note), .gitattributes (line endings only, no LFS).
- Setup.ps1 parse-checked with the PowerShell 5.1 parser; `Setup.ps1 -CheckOnly` ran on this PC: all prerequisites found (VS 2022 BuildTools, NASM, UE 5.8). Its marker file was removed afterwards. Steps 2-8 were NOT run (no ISO used, no builds started).
- Audit: git add -A; 56 files + submodule gitlink staged, 345,265 bytes, nothing > 5 MB. Path grep clean. Text grep found one more personal path (tools/generate_trilogy_joint_dumps.py, backslash form); unstaged it with `git rm --cached` (index only, no commit existed yet so `git restore --staged` could not run; the file on disk is untouched) and added it to the hold list. Re-grep clean. Listing in docs\GITHUB_AUDIT.txt.
