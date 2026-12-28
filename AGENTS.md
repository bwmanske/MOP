# Agent guidance — MediaOrganizer

## Current phase: Phase 7 implementation

Before working, read:
- docs/REQUIREMENTS.md
- docs/DECISIONS.md
- docs/OPEN_QUESTIONS.md
- docs/DETAILED_DESIGN.md
- docs/WORK_FLOWS.md

Phases 1–6 are approved and merged. Phase 7 is authorized on `feature/phase-7`. Use isolated synthetic fixtures only. Production access remains prohibited. Do not start Phase 8 without explicit user authorization.

Phase 6 covers movie and TV reconciliation, Plex coverage checks, grouped review and Dry Run staging plans. Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Encoding and quarantine remain deferred. Plex replacements and source cleanup are out of scope. Use simulated provider responses in tests. Do not send private metadata or credentials to live services during development.

Ask focused questions as needed. Record new user requirements and accepted decisions, resolve open questions as answers arrive, and distinguish proposals/assumptions from confirmed requirements. Later explicit user decisions override earlier proposals. Do not invent missing policy.

## Technology preferences

MOP — Media Organizer for Plex targets Windows 11 x64. Use Visual Studio with MSVC and CMake. Use HandBrakeCLI, FFmpeg and FFprobe as external utilities. The Phase 5 libVLC evaluation is documented in the detailed design. Embedded playback uses FFmpeg and FFprobe.

Windows native desktop, C++17, CMake, GDI+ style native GUI, SQLite, portable single executable and embedded resources where practical, no browser UI. Integrate the user's existing HandBrake/HandBrakeCLI presets, metadata providers TMDB/TheTVDB and optional OpenRouter. See requirements for precise naming, audio and subtitle rules.

## Safety and data handling

- Do not access actual media shares or scan the user's library. Use a separate workspace for isolated synthetic tests when authorized. Keep configured production paths intact. Future production access requires successful testing and explicit authorization.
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
