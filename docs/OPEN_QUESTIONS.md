# MediaOrganizer — Open questions

The three cleanup questions from the requirements review are resolved in sections 11 and 13 of REQUIREMENTS.md. The following items remain deferred.

## Quality and encoding
- Final Plex placement and backup procedures are deferred at the user's request.

## Acceptance criteria
- Validate identification confidence on independently labeled representative examples. Synthetic test scores do not establish the 99% production acceptance target.
- After separate authorization, verify TMDB and TheTVDB responses, translations, artwork and rate limits against live services.
- Set a minimum acceptable LAN scanning speed after baseline measurements are available.

## Validation before adoption or distribution
- Evaluate libVLC for embedded previews and synchronized comparisons before selecting the playback engine.
- Verify tool capabilities and review third-party licensing for the specific builds selected for distribution.

## Development status
- Phases 1–3 are approved and merged. Phase 4 is authorized. Phase 5 requires separate approval.
- The working Phase 4 boundary is read-only comparison through keeper selection. Confirm timing for synchronized playback and quality recommendations separately.
- Validate visual confidence on independent labeled pairs, including close edits and color changes. Report false positives, missed positives and sample coverage.
