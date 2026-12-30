# Agent guidance — MediaOrganizer

## Phase 17 local workflow checks

Before working, read:
- docs/ROADMAP.md
- docs/REQUIREMENTS.md
- docs/DECISIONS.md
- docs/OPEN_QUESTIONS.md
- docs/DETAILED_DESIGN.md
- docs/WORK_FLOWS.md

Phases 1–16 are approved and merged. Phase 17 covers local synthetic workflow checks. SMB, test Plex access and LAN measurements are deferred. Phase 18 requires separate explicit approval. See [the roadmap](docs/ROADMAP.md) for proposed work.

Phase 6 covers movie and TV reconciliation, Plex coverage checks, grouped review and Dry Run staging plans. Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Phase 9 covers encoding plans, track selection, naming, preflight and a persistent Dry Run queue. Phase 10 validates exported HandBrake presets, stream compatibility, subtitle timing, candidate cut points and available space in Dry Run. Phase 11 permits actual processing only inside the opt-in synthetic test executable, with generated inputs and presets in an isolated local build directory. Phase 12 extends these isolated fixtures to multiple audio streams, external subtitles, anime defaults and variable frame rates. Phase 13 adds generated format, surround, episode continuity and matching-edition combination tests on `feature/phase-13`. Phase 14 uses `feature/phase-14` and an opt-in desktop build, `MOPSandbox`, with generated disposable movies and presets only. Keep execution out of normal `MOP` builds and Dry Run. Do not connect live services, reuse real settings, accept external media or shut down Windows. Phase 15 uses disposable local fixtures for quarantine and restoration on `feature/phase-15`. Phase 16 permits cleanup only on generated fixtures owned by the opt-in `cleanup_tests` executable. Do not connect to Plex or use actual downloads. Never turn preview rows into execution approvals. Keep replacement and source cleanup simulations out of both desktop executables. Use simulated provider responses in tests. Do not send private metadata or credentials to live services during development.

Ask focused questions as needed. Record new user requirements and accepted decisions, resolve open questions as answers arrive, and distinguish proposals/assumptions from confirmed requirements. Later explicit user decisions override earlier proposals. Do not invent missing policy.

## Technology preferences

MOP — Media Organizer for Plex targets Windows 11 x64. Use Visual Studio with MSVC and CMake. Use HandBrakeCLI, FFmpeg and FFprobe as external utilities. The Phase 5 libVLC evaluation is documented in the detailed design. Embedded playback uses FFmpeg and FFprobe.

Windows native desktop, C++17, CMake, GDI+ style native GUI, SQLite, portable single executable and embedded resources where practical, no browser UI. Integrate the user's existing HandBrake/HandBrakeCLI presets, metadata providers TMDB/TheTVDB and optional OpenRouter. See requirements for precise naming, audio and subtitle rules.

## Safety and data handling

- The user authorized read-only access to select and copy 100–200 representative media files to a separate private workspace for Phase 8. Limit that permission to preparing and verifying the collection. Run application tests against the copies in Dry Run. Keep production settings, originals and services untouched. A production inventory scan or live service test requires separate authorization. Keep filenames, paths, hashes, settings, logs, databases, reports and all media outside the public repository.
- Do not change production Plex, source, staging or quarantine paths without explicit authorization and the application's approval requirements.
- Dry Run must allow persistent SQLite writes, identification caches and review decisions while prohibiting modifications to media files/directories, including copying, moving, renaming, deletion, quarantine moves and output encodes. Keep simulated/planned actions distinct from completed actions.
- Require manual confirmation for directory renames and human review for consequential decisions. Use conservative duplicate detection. Do not automatically remove media based on an uncertain match or LLM suggestion.
- Respect SMB/NTFS path constraints; don't infer deletion from inaccessible/offline shares. Never silently overwrite or truncate a path.
- Preserve human-reviewed title corrections across scans. Do not automatically delete or reset the database. User may decide to rebuild it.
- Remove a quarantine file record only on confirmed removal. Retain the separate activity entry under the approved 30-day log policy.
- Never place real API keys in source, examples, docs, logs or Git commits. Do not transmit full media contents or sensitive paths to an external service without approval.
- Stay within the authorized phase, use incremental changes and tests, and verify destructive-operation safeguards before production use.

## Documentation and local workflow

Use feature branches for changes and reserve main for stable milestones. The project license is GPL-3.0-only. Review third-party redistribution terms before distributing any dependencies.

This is the public MOP repository. Track reviewed project documentation here. Keep private notes, machine-specific configuration, credentials, personal library details and local paths outside the public history. Review new files and ignore rules before publication.

Keep this file at repository root; maintain requirements and decision history in docs/. Review relevant project changes before modifying documents. Do not commit changes, install software or access real media simply because this file lists desired dependencies. Ask the user when decisions or authorization are missing.
