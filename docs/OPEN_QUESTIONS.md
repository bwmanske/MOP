# MediaOrganizer — Open questions

The three cleanup questions from the requirements review are resolved in sections 11 and 13 of REQUIREMENTS.md. The following items remain deferred.

## Quality and encoding
- Monitor concurrent sandbox preflight. One two-job run stopped at the combined preflight assertion. The original diagnostic did not identify the failing condition. The sandbox now serializes the short planning and preset checks, logs review details in tests and still runs encodes concurrently. Three consecutive desktop suite repeats passed. The original cause remains unconfirmed.
- Investigate intermittent single-episode trim timing before live encoding. During Phase 14 testing, one generated 10 fps encode had a 185 ms first interval. Verification blocked publication. Three unchanged repeats and the final full suite passed. Keep rejecting this gap even when the frame count is correct.
- Final Plex placement and backup procedures are deferred at the user's request.
- Identify reliable server evidence for a new file at an unchanged path. Phase 16 supplies a simulated observation generation and file version. Confirm actual server capabilities before relying on either. Validate download group membership and stability separately from the generated fixture manifest and simulated clock.

## Acceptance criteria
- Validate identification confidence on independently labeled representative examples. Synthetic test scores do not establish the 99% production acceptance target.
- After separate authorization, verify TMDB and TheTVDB responses, translations, artwork and rate limits against live services.
- Set a minimum acceptable LAN scanning speed after baseline measurements are available.

## Validation before adoption or distribution
- The [Phase 17 review](WORK_FLOWS.md#phase-17-local-workflow-review) records desktop integration gaps. The local watcher and the simulated spending ledger belong to the test executable. Validate ongoing desktop monitoring, assistance status and spending controls, consolidated activity history and the remaining approval screens before deployment. The user deferred SMB and Plex server tests and LAN measurement.
- Monitor the desktop window test for intermittent command timeouts. One Phase 16 corrective run timed out. The clean Release suite passed all 23 tests and three further window and cleanup runs passed without increasing the timeout. The cause is unconfirmed.
- Phase 15 uses a local same-volume rename and simulates an unavailable source by withholding its root. Validate actual SMB disconnections and cross-volume recovery separately before live quarantine. The desktop sample has a fixed alternative restore directory. General destination selection and the full review filters remain for integration testing.
- Validate audible A/B switching, long playback and network buffering using separately authorized fixtures. Expand timing coverage beyond the synthetic variable-rate and positive-offset examples. Evaluate picture and soundtrack rankings against independent human reviews.
- Verify tool capabilities and review third-party licensing for the specific builds selected for distribution.

## Development status
- Phases 1–16 are approved and merged. Phase 17 covers local synthetic workflow checks. SMB, test Plex access and LAN measurements are deferred. Phase 18 requires separate explicit approval.
- Phase 6 includes movie and TV reconciliation, Plex coverage, grouped review and Dry Run staging plans.
- Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Phase 9 adds Dry Run encoding previews. Live encoding and quarantine remain deferred.
- Phase 10 validates preset exports, streams, subtitle timestamps, candidate cuts and free space in Dry Run. Before live execution, confirm effective encoder behavior, no burn-in, dialogue synchronization, story continuity and the actual output size. Recheck capacity immediately before any future write. A preview is never an approval.
- Phase 11 uses generated single-soundtrack fixtures. Before any live processing, verify effective HandBrake audio choices with multiple soundtracks, personal preset exports, external subtitle formats and real-world timing under separate authorization. Explicit track selection in a synthetic MKV trial produced MP3 despite an AAC export. Always check the resulting stream.
- Phase 14 uses a dedicated three-row desktop sandbox with generated movie inputs and simulated shutdown. Real media, personal presets, production queue integration, real shutdown and service interoperability require later validation and permission. Phase 15 tests quarantine only with disposable fixtures.
- Phase 13 checks known visual markers, generated tones and plain text cues. Independently validate real cuts, dialogue offsets, subtitle styling and other channel layouts before relying on these results outside the lab.
- Phase 12 expands isolated tests. Personal presets, additional subtitle formats, real dialogue synchronization and other frame cadences still require separate validation. Do not treat generated test results as approval to process live media.
- Establish independently reviewed title and duplicate labels for representative acceptance testing. Keep calibration examples separate. Filename-derived expectations and technical stream counts cannot establish identification accuracy.
- Before production staging, verify permissions, stable file identifiers, drive mappings, disconnection and recovery on separately authorized SMB fixtures. Confirm destination capacity under representative quotas.
- Confirm server paths and library access against a separately authorized Plex test instance. Check GUID coverage, pagination, refresh behavior and metadata agents. The synthetic fixtures do not establish compatibility with every server or path mapping.
- Validate frame-rate adjustment on independent conversions, variable frame rates, alternate cuts and unrelated programs with similar durations. A successful retest of the calibration pair does not establish production accuracy.
- Validate the low-detail review score on a held-out sample. Check dark scenes, repetitive credits, different edits and differently timed encodes. Keep missed cases in the report even when a file is unreadable.
- Validate visual confidence on independent labeled pairs, including close edits and color changes. Report false positives, missed positives and sample coverage.
