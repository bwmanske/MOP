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
- Phases 1–4 are approved and merged. Phase 5 is authorized. Phase 6 requires separate approval.
- The Phase 5 scope includes synchronized playback, external review tools and automated quality and upgrade recommendations. Media operations remain on hold.
- Validate visual confidence on independent labeled pairs, including close edits and color changes. Report false positives, missed positives and sample coverage.
