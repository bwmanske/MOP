# MediaOrganizer — Open questions

The three cleanup questions from the requirements review are resolved in sections 11 and 13 of REQUIREMENTS.md. The following items remain deferred.

## Quality and encoding
- Final Plex placement and backup procedures are deferred at the user's request.

## Acceptance criteria
- Validate identification confidence on independently labeled representative examples. Synthetic test scores do not establish the 99% production acceptance target.
- After separate authorization, verify TMDB and TheTVDB responses, translations, artwork and rate limits against live services.
- Set a minimum acceptable LAN scanning speed after baseline measurements are available.

## Validation before adoption or distribution
- Validate audible A/B switching, long playback and network buffering using separately authorized fixtures. Expand timing coverage beyond the synthetic variable-rate and positive-offset examples. Evaluate picture and soundtrack rankings against independent human reviews.
- Verify tool capabilities and review third-party licensing for the specific builds selected for distribution.

## Development status
- Phases 1–6 are approved and merged. Phase 7 is authorized. Phase 8 requires separate approval.
- Phase 6 includes movie and TV reconciliation, Plex coverage, grouped review and Dry Run staging plans.
- Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Encoding and quarantine remain deferred.
- Before production staging, verify permissions, stable file identifiers, drive mappings, disconnection and recovery on separately authorized SMB fixtures. Confirm destination capacity under representative quotas.
- Confirm server paths and library access against a separately authorized Plex test instance. Check GUID coverage, pagination, refresh behavior and metadata agents. The synthetic fixtures do not establish compatibility with every server or path mapping.
- Validate visual confidence on independent labeled pairs, including close edits and color changes. Report false positives, missed positives and sample coverage.
