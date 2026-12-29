# MOP project roadmap

**Phases 1–12 are approved and merged into `main`. Phase 13 is in progress on `feature/phase-13`.** Phase 14 and later phases remain proposals. Each phase needs separate approval before work begins.

The desktop application can scan, compare and review media, perform explicitly approved staging moves, and preview encoding jobs in Dry Run. Actual encoding has been tested only with generated media in isolated test programs. Desktop encoding, quarantine and production use remain pending.

## Completed phases

The phase numbers link to the original [decision history](DECISIONS.md). Completion refers to the approved scope of each phase. Production acceptance is still pending.

| Phase | Milestone | Delivered and tested |
| --- | --- | --- |
| [1](DECISIONS.md#phase-1-authorization) | Windows application | Native main window, light and dark themes, settings, path checks and visible Dry Run controls. |
| [2](DECISIONS.md#phase-2-authorization) | Storage and scanning | SQLite integrity checks, backups, recovery and activity history. The [scanning extension](DECISIONS.md#phase-2-scanning-extension) added read-only discovery, persistent inventory, scheduling, pause and resume. |
| [3](DECISIONS.md#phase-3-authorization) | Identification | Movie and episode matching through TMDB and TheTVDB, cached results, confidence scoring and persistent manual corrections. |
| [4](DECISIONS.md#phase-4-authorization) | Duplicate detection | Exact and visual comparisons, evidence for possible matches and review of preferred copies. |
| [5](DECISIONS.md#phase-5-authorization) | Playback and quality | Synchronized previews, audio and picture comparisons, quality rankings and upgrade recommendations. |
| [6](DECISIONS.md#phase-6-authorization) | Plex reconciliation | Movie and TV coverage checks, grouped review and Dry Run staging plans. |
| [7](DECISIONS.md#phase-7-authorization) | Staging transfers | Explicitly approved moves, space checks, SHA-256 verification, retry and interrupted transfer recovery on synthetic data. |
| [8](DECISIONS.md#phase-8-authorization) | Representative media review | Dry Run testing on isolated copies. Reviewer feedback improved episode numbering, playback review and comparisons across frame rates. These examples were used for calibration. |
| [9](DECISIONS.md#phase-9-authorization) | Encoding previews | Persistent Dry Run queue with proposed presets, soundtracks, subtitles, output names and review reasons. |
| [10](DECISIONS.md#phase-10-authorization) | Preflight checks | Read-only validation of preset exports, stream compatibility, subtitle timing, candidate cuts and free space. |
| [11](DECISIONS.md#phase-11-authorization) | Synthetic processing | Isolated HandBrake and FFmpeg tests for encoding, remuxing, pass-through, episode splits, editions, metadata and output verification. |
| [12](DECISIONS.md#phase-12-authorization) | Track selection and timing | Generated multi-audio, anime, external subtitle and variable frame rate cases. Verified cue order, track origin, default and accessibility flags, and rejection of shifted subtitles before encoding. |

## Current and proposed phases

The order below follows the [detailed design](DETAILED_DESIGN.md) and [open validation questions](OPEN_QUESTIONS.md). The [requirements](REQUIREMENTS.md) and [approved workflows](WORK_FLOWS.md) govern behavior if the schedule changes.

| Phase | Proposed work | Evidence needed to finish |
| --- | --- | --- |
| [13](DECISIONS.md#phase-13-authorization) | **In progress. Expand isolated processing tests.** Exercise SD through 4K, surround sound, more subtitle formats and frame rates, single episodes and files containing three or more episodes. Test combining tracks from matching editions using generated inputs. | Verify actual resolution, audio layout, synchronization, selectable subtitles and story continuity. Hold uncertain cuts, drifting tracks and incompatible editions for review. |
| 14 | **Connect the desktop queue to processing in a sandbox.** Use disposable media and simulated services. Add fresh job approval, capacity checks, pause, restart, progress, notifications and safe shutdown handling. | Complete an approved job into an isolated Encode Destination. Recover from interruption, full storage and failed verification without losing the staged input. Dry Run cannot start an encode. |
| 15 | **Quarantine and restoration.** Exercise reason-specific retention, multi-episode coverage, combined sources, restore conflicts and failed jobs on disposable files. | Protect every contributing original until all required outputs are verified. Confirm skipped episodes against both inventories. Demonstrate restoration and safe recovery when a share is offline. |
| 16 | **Plex verification and cleanup.** Simulate external placement, grouped refreshes, replacement detection, source cleanup and download exclusions. Test destructive operations only on disposable fixtures. | Require evidence for the specific new file on disk and in Plex before automatic removal of eligible Encoded Originals. Stale records, incomplete downloads and inaccessible paths must block affected cleanup. |
| 17 | **Complete workflow and integration checks.** Review coverage of naming, approval screens, monitoring, service failures, optional OpenRouter limits and activity history. Exercise an isolated SMB share and test Plex server with separate permission. | Verify path mapping, permissions, quotas, disconnect recovery, refresh behavior and approval boundaries. Measure LAN throughput and agree on a minimum. Record any remaining requirements gaps. |
| 18 | **Independent acceptance on private copies.** With separate permission, test personal preset exports, independently labeled media, real dialogue, playback and provider responses. Keep calibration cases separate. | Meet the accuracy targets below, review cut points and recommendations with a person, and issue a formal report covering failures, fixes and retests. Keep private evidence outside the repository. |
| 19 | **Read-only production pilot.** After acceptance and explicit access approval, start with a limited selection in Dry Run. Compare inventory, matches, Plex coverage, intended names, capacity and proposed actions with expectations. | Confirm zero media changes and no automatic Plex refreshes. Resolve discrepancies before proposing any production writes. |
| 20 | **Controlled live pilot.** After separate authorization and successful safety checks, stage and process a small approved batch. Review verified outputs before any manual Plex placement. Validate restoration before enabling eligible cleanup. | Trace each file from approval to verified output and account for every original. Demonstrate recovery and stop on unexpected changes. Defer any step whose placement or backup procedure remains undecided. |
| 21 | **Release readiness.** Close remaining acceptance issues, review third-party licensing and external tool versions, test portable packaging, and document startup, backup, recovery and manual updates. | Verify a clean installation and upgrade, repeat safety tests, and present release notes and final results for approval before wider use or distribution. |

## When to use real data

- **Private copies first.** Phase 8 permission covered that collection only. Obtain fresh permission for additional media access, personal presets and live service tests. The first proposed use of independently labeled copies is Phase 18.
- **Measure accuracy before production.** At least 99% of automatically accepted titles must be correct on the representative collection. High-confidence duplicate classifications must have zero false positives. Report sample counts, missed matches and unreadable items. Resolve all failed acceptance tests before deployment.
- **Keep production access separate from permission to write.** Phase 19 proposes read-only access. Dry Run may persist database changes and review decisions, but must leave media files and directories unchanged. A preview never authorizes a live action.
- **Keep final placement under user control.** Verified files stay in Encode Destination. Final Plex placement and backup procedures remain undecided. Existing Plex replacements, directory renames and combining sources each require individual approval. No automatic transfer into Plex is planned.

## Maintaining this roadmap

After each approved merge, move the milestone into the completed table and link its decision record. Revise proposed scope when priorities change. Keep the next phase on hold until explicitly authorized.
