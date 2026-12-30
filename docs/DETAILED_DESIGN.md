# MediaOrganizer | Detailed design for review

**Phase**  Phases 1–16 are approved and merged. Phase 17 covers local synthetic workflow checks. SMB, test Plex access and LAN measurements are deferred. Phase 18 requires separate explicit approval.

The approved behavior is recorded in [Requirements](REQUIREMENTS.md) and [Decisions](DECISIONS.md). Component boundaries, storage structures, screens, tool choices and failure handling below are proposed design choices. [Open questions](OPEN_QUESTIONS.md) distinguishes deferred policy from items needing later validation.

## 1. Operating model

A native Windows desktop session manages one inventory. A reviewer can work on a season while inventory scans, visual comparisons and approved encodes continue. An identification describes content. A file describes a physical copy. An approval covers a particular proposed action on a particular revision of a file. None of these substitutes for another.

| Stage | Durable result | What allows progress |
|---|---|---|
| Discover | Observations by location and scan coverage | Reachable path, exclusions checked, stable file |
| Identify | Candidate titles, evidence and decisions | Accepted identification or review |
| Compare | Edition, quality and duplicate evidence per copy | Conflicts resolved and keeper selected where needed |
| Plan | Exact paths, tracks, intervals and expected effects | Naming questions answered and required approvals recorded |
| Execute | Per-item progress and verified outputs | Current approval, live mode and successful preflight |
| Retain | Protected originals and links to required outputs | All required outputs verified before moving originals |
| Reconcile | Evidence of the specific outputs on disk and in Plex | Cleanup eligibility checked again before removal |

### Component responsibilities

| Component | Owns | Boundary |
|---|---|---|
| Native shell | Navigation, settings, selection, comparisons and approval prompts | Displays saved state. Sends user intent without manipulating media. |
| Coordinator | Scheduling, pause, cancellation, resource reservations and restart | Admits work only when dependencies and the current mode allow it. |
| Inventory | Directory coverage, file identity, stability, scan history and change detection | Observations never initiate deletion directly. |
| Identification and comparison | Provider candidates, quality evidence, track selection and timeline analysis | Produces reviewable recommendations. |
| Plan and review | Before-and-after changes, affected files, conflicts and approvals | Invalidates affected approvals if material facts change. |
| Media operations | Filesystem changes, transfer verification, metadata, queue and recovery | Sole authority for local media writes and output-producing tools. |
| Service connections | Metadata requests, Plex inventory and refresh, OpenRouter limits | No provider can approve a file operation. |
| Data services | SQLite transactions, exports, backups, settings and logs | Keep application data separate from reviewed media. |

Each background task returns its inventory revision with its results. Ignore stale results if a file changed or a reviewer intervened. The UI reads small pages of summaries. Loading a poster, moving a network file or decoding a comparison never blocks navigation.

## 2. Locations, installation and startup

| Purpose | Proposed location or rule |
|---|---|
| Authoritative project documents | The docs directory in the MOP repository. |
| Preferred project area | A dedicated volume for design snapshots, future work products and isolated testing when suitable. |
| Future test case | A unique run directory on the dedicated test volume with independent Source, PlexFixture, Staging, Encode, Quarantine, Data and Reports folders. No real drive lists, credentials, Plex server or paid services in a synthetic run. |
| Normal data | %APPDATA%\\MediaOrganizer by default. Backups under Backups unless overridden. |
| Startup settings | Beside the executable when writable. Otherwise use the approved per-user fallback. Check directory access without creating a temporary probe. Keep settings, recovery copies and temporary files outside media folders. Keep settings outside SQLite. |
| Media destinations | Use explicitly configured roots. Never infer a Source or Plex root from the location of the workspace. |

Check the identity, permissions and capacity of a selected volume before work. If a drive letter points to an unexpected volume, suspend affected tasks. If the workspace is unavailable, offer an isolated alternate workspace. Never silently redirect pending transfers. Keep test roots, data and output paths outside cleanup scopes. Flag overlapping roles before scheduling. A nested Plex or staging path must not inherit raw-source cleanup.

At launch, load settings and identify the selected database. Allow only one active application instance per database, including when different paths resolve to it. A second launch for the same database should direct the user to the active session. Verify database integrity, detect tools and check the presence of credential variables. Restore Dry Run and queue state before scheduling anything. Reconcile interrupted operations before resuming jobs. Consolidate missed scans by root. A missing tool disables only its dependent functions. A failed integrity check stops inventory writes pending user-approved restore or rebuild.

**Platform and releases.** MOP — Media Organizer for Plex runs as `MOP.exe` on Windows 11 x64. Use Visual Studio, MSVC, C++17 and CMake with native Windows controls, GDI+ and SQLite. Updates are manual initially. Develop on feature branches and promote stable milestones to `main`. MOP uses [GPL-3.0-only](../LICENSE). Review the licenses of the actual dependency builds before distribution.

**External tools.** Use HandBrakeCLI with user presets, FFprobe for stream inspection and FFmpeg for decoding, remuxing and metadata operations. Keep executable paths configurable. Validate required functions against installed versions before relying on them. The Phase 5 playback evaluation and engine choice are recorded in section 5.

## 3. Desktop interaction

A persistent header shows mode, current scope, offline locations and active work. The left navigation selects a workspace. The center lists grouped items. A details pane shows evidence and proposed changes for the current selection. The footer displays progress, speed, remaining work and pause controls. Support keyboard navigation and scalable text. Keep names selectable and expose full paths even when display space is limited.

| Workspace | Main interaction |
|---|---|
| Overview | Start a scan, inspect blocked jobs and open review categories from the latest summary. |
| Library | Switch between movies, series, seasons and physical copies. Show inventory and Plex status independently. |
| Review | Filter pending, deferred, unidentified, naming and integrity items. Show required individual decisions before submission. |
| Compare | Link or separate playback positions, adjust offset, step frames, switch audio, inspect differences and choose a copy. |
| Encoding | Show pending, active, paused, waiting, failed and verified items. Distinguish pause queue from pause current job. |
| Quarantine | Filter by reason and origin, preview restoration conflicts and confirm count and storage before deletion. |
| Activity | Separate actual actions from simulations. Offer CSV export and the approved cleanup controls. |
| Settings | Locations, appearance, scanning, limits, playback, encoding, services, recovery and startup. |

**Light and Dark.** First launch uses Light. Save theme selection in application settings. Apply changes immediately across windows, comparison panes, tables, prompts and progress indicators without resetting selections. Proposed Light colors use white surfaces, #172033 text and #1556A0 accents. Dark uses #18202B surfaces, #F1F5FA text and #9CCBFF accents. Pair warnings and mode changes with icons and words. Honor Windows high-contrast settings. Keep video and artwork colors unchanged. Check focus visibility, disabled controls and selected rows in both themes.

### Review of diacritics

1. Preserve the spelling read from disk. For proposed names, detect both composed letters and letters followed by combining marks. Use Unicode normalization on a comparison copy only. Never normalize the path used to open the original.
2. For a proposed filename or folder containing diacritics, show the original and suggested spelling side by side. For example, “Amélie (2001).mkv” and “Amelie (2001).mkv”. Highlight changed letters. Offer **Keep original**, **Use suggested spelling**, **Edit** and **Decide later**. Keep original is the safe selection. No response leaves the affected proposal pending.
3. Suggest only unambiguous base letters. If a character has no straightforward equivalent, preserve it for manual editing. Do not transliterate entire scripts. Do not change a provider title, embedded title or original-name history because of a path decision.
4. Recheck the entire planned batch for collisions, including case-insensitive destinations. If “Amelie (2001).mkv” exists, block that target and show both copies. Revalidate path length, reserved names and downstream tool limits after edits.
5. Save the decision against this proposed name and file revision. Reuse it when reopening the same review. Do not generalize it to unrelated titles. Folder changes still require individual approval. Dry Run can save a spelling choice without executing a rename.

## 4. Inventory and persistence

Use a serialized writer and short read transactions on a local database. Keep long-running network and decoding work outside transactions. Use a local write-ahead log only where supported. If a selected data path cannot safely host the live database, explain the problem and let the user choose a suitable local path. Backup destinations are separate from the live database.

### Phase 2 implementation

The Windows SQLite library supports a single writer using the rollback journal. Settings stay separate. Startup verifies integrity, foreign keys and database identity before accepting writes. Each backup is staged and verified before publication. The application tracks revisions and the last successful automatic backup day per inventory. Only verified, matching automatic snapshots count toward rotation. Manual copies and preserved originals stay outside this rotation.

Recovery verifies the candidate before replacing the database and retains the previous file. Unresolved SQLite companion files stop replacement. A separate decisions file carries title corrections and identification choices. Conflicts retain the saved choice unless explicitly accepted. Activity is stored separately from review decisions. The cleanup cutoff is strictly older than 30 days.

Startup and recovery compare table, index and trigger definitions against a fresh reference schema for the supported version. A missing database with a remaining journal, WAL or shared memory file requires manual review before initialization. The instance lock uses the resolved directory across Windows sessions. Reject live databases with multiple hard links before opening or replacing them.

Activity records identify the operation and use fixed SQLite error descriptions or filesystem error codes to avoid exposing private values. Events awaiting a writable database stay in memory for the current session. Conflict review provides separate scrollable fields for the identifier and both decisions. Keeping the saved decision is the default.

### Logical records

| Record | Identity and relationships | Information retained |
|---|---|---|
| Root and scan | Root identity, scan ID, covered subtree | Role, volume/share identity, schedule, exclusions, checkpoints, errors and completed coverage |
| File and revision | Stable inventory ID, successive observed revisions | Exact path, previous paths, size, timestamps, availability, analysis status and verified hashes |
| Content and edition | Movie or series identity, season, episode, edition | English name, years, provider IDs, ordering, special cases and confirmed language exceptions |
| File contents | Revision linked to one or more content units | Sequence, split boundaries, keeper status and skipped-episode evidence |
| Tracks and analysis | Revision plus track or analysis type | Stream attributes, selected language and role, integrity evidence, visual comparisons and analysis version |
| Candidate and review | File or pair, scope, evidence revision | Confidence, reasons, rejection, override, deferral and spelling choice |
| Plan, item and approval | Batch, action, input revisions, target and dependencies | Mode, proposed effects, decision scope, revalidation and approval state |
| Job, attempt and output | Plan item linked to inputs and required outputs | Status, offsets, preset, retries, completion evidence and Plex confirmation |
| Quarantine entry | Original file and expected replacement set | Original/current paths, all reasons, primary reason, retention class and restore state |
| Service and activity | Request identity or event ID | Redacted cache, retry eligibility, budget period, actions, failures and simulation status |

Keep physical files separate even when identical. A combined output can have several input links while its embedded history lists only the video source filename. One input can require several outputs. Index current locations by root and path, reviews by status and grouping, and pending work by eligibility. Preserve searchable path history for active files independently of activity retention.

Checkpoint successful subtrees. A disconnected, unreadable or excluded subtree cannot prove absence. Resolve possible moves before removing confirmed missing records. Treat a replacement at an old path as a new file when its content differs. Reuse manual identity for certain copies and refer ambiguous changes to review. Never let an older automated result overwrite a user decision.

Check integrity at startup. Use consistent database snapshots for daily changed-data backups. Verify a new snapshot before rotating the seven automatic copies. Keep manual backups outside rotation. On corruption, offer recovery from a verified copy or a user-approved rebuild. Preserve settings. After rebuild, offer import of corrections and review conflicts. Reconcile any restored queue with current files before execution.

## 5. Identification and comparison

### Phase 3 implementation

SQLite schema 4 adds a review queue, normalized provider candidates, query cache and provider health. The scanner queues stable, hashed Source and Plex videos after move reconciliation. Review requires a complete current pass and matching root, exclusions and stability rules. Removed or unavailable roots and Quarantine cannot initiate title requests. Changing those rules requires a new complete scan.

Inventory and title lookup are separate actions. The worker checks the cache before making a request. The key includes media type, parsed title, year, numbering and any direct provider ID. Refreshing an individual file bypasses the cache. Successful responses are reduced to candidate fields. A write transaction never spans network access. Cached results commit in groups of up to 64. Provider errors leave unresolved work pending. The application uses the Windows HTTPS client and JSON projection, rejects redirects and loads artwork from provider image hosts on request.

Schema 5 adds the observed path, parsed evidence, retry request, conflict flag and scoring settings for each review item. When a move changes title, edition, media type, season, episode numbers or episode names, clear stale candidates and flag existing manual decisions for review. Retain the identification for a move with unchanged evidence. Reassess affected rows when evidence, shared cache entries, imports or thresholds change. Keep unresolved manual searches separate from cached suggestions. Repeat the same search across restarts. An authoritative no-match withdraws the old suggestions. Deferring a lookup removes its pending retry.

Review decisions use the existing export and conflict review mechanism. For an edited file on the same physical record, update the verified decision key to include the current stable digest so that a rebuilt inventory can recognize it. Rejections include the revision digest and provider record and remain visible after other searches. A replacement receives independent work. Confirmed decisions take precedence over later searches. Applying a series correction requires explicit approval for each eligible episode and revalidation before saving. Selected-file refresh validates file ID, path, revision and decision key before any requests. The Phase 4 comparison step handles certain copies.

The provisional evidence score uses 75 points for an exact title, 65 for a matching alternate or 35 for a different provider suggestion. Add 20 for matching years and 10 for confirmed aired numbering, capped at 100. A matching name and year are required for automatic acceptance. Ambiguity, contradictory dates and unresolved or conflicting episode evidence require review. These bands need calibration against independent representative examples before production use.

### Phase 4 implementation

Compare uses stable, nonempty videos with a full SHA-256 and a physical identity from the current completed scan scope. Exclude hard links. Within each digest group compare the first inventory record to each additional copy. Compare remaining preferred copies until a keeper is established or the reviewer explicitly defers or separates them. Reject circular preferences. Additional comparisons never increase the space estimate. Keep all physical records. A manual identification can supply a derived label for a matching copy. Skip conflicting verified records, changed evidence, differences in edition or episode sequence, deferred and retrying titles, rejected matches and distinct pairs. Derived labels carry an Exact copy indicator. Withdraw them when the target evidence changes and reassess against eligible direct confirmations. Recompute them from inventory on rebuild.

Schema 7 retains the digest-indexed samples and adds continuity evidence and outstanding fresh analysis requests. FFprobe reads stream details. FFmpeg decodes 32 evenly spaced 12 × 12 luminance and chroma samples for candidate retrieval. A second pass checks 128 to 4,096 positions at 4 × 4 resolution. Only equal-duration videos with complete evidence, intervals no longer than three seconds, agreement across all checked positions and an initial score of at least 99 can reach the high band. Missing continuity evidence keeps the result below the configured high threshold. An observed gap requires review and prevents keeper selection. Old sparse-only results remain below the high band pending reanalysis. Very short edits may still fall between samples.

Analysis uses a separate SQLite connection. Keep decoding outside write transactions, validate physical files and timestamps under a read lock, and commit completed samples independently. A fresh request records the affected digests before decoding. Pause, restart and scan preemption preserve outstanding work. Show unfinished refreshes as pending and block decisions on those results. Publish the replacement evidence for the active scope together. Preserve matches outside that scope. Review, Library and Compare remain accessible while analysis runs. The desktop holds one displayed pair and revalidates its revisions, identification, paths, technical details, scores and decision before saving.

Retrieve candidates by shared visual patterns in the body of the video or by title, then check duration. Bound common-pattern buckets and compare one representative per digest. Test offsets up to four sample positions in each direction. Discount flat frames, require varied scenes in both middle quarters and compare color as well as luminance. Score the matched fraction with an error penalty. Cap shifted or materially different runtimes below the default high band. Suspected reordering and conflicting identification, edition or episode clues block preferred-copy selection. Sparse samples can miss short edits and offsets between samples. Scores are provisional. Representative calibration remains outstanding.

Save preferences, deferrals and distinct decisions against the two physical revisions using full digest, physical identity, length and modification time. Store the preferred physical revision independently of display order. Upgrade old pair keys only when both original bindings can be verified in the version 6 database. Revalidate before saving. Return a decision to pending through Show decisions. Summaries attribute each additional exact copy to its folder in inventory order. Potential storage counts unblocked extra exact copies excluding distinct decisions. Visual pairs are reported separately. No choice or estimate authorizes a file operation.

### Phase 5 playback and quality

The local libVLC 3.0.24 evaluation used two silent synthetic clips. Both reported 32 seconds and sought to 8.0 and 8.5 seconds. The probe crashed during stop both with and without the native frame-step call. This result concerns the tested integration. The selected implementation uses configured FFmpeg and FFprobe executables with native Windows video surfaces and audio output. No runtime is bundled.

**Viewer.** Check the selected inventory revision and physical file before opening. Decode to memory through pipes using local file input and a read lock. A native owned window presents one or two previews. A common clock displays one-second batches at 24 fps, with a second batch prepared in the background. Preview frames are letterboxed at 480 × 270. Use the video stream duration when available and account for the Matroska time origin when falling back to its end timestamp. Query FFprobe in the source time base and show the frame covering the requested time. Step to the adjacent presentation timestamp. Opening another selection retires the previous viewer and its callback. Hide stale frames and suspend preferences while seeking or after a decode failure. Repositioning cancels obsolete work. The offset is B minus A. Clamp linked positions to the shared range. Independent seeking selects the active pane. Relinking retains the current difference. Use the first audio stream of the selected file, or mute. An unavailable audio output leaves the picture usable. The separate Open player action honors the configured executable or Windows association. Show in folder asks Explorer to select the file.

**Evidence.** Schema 9 adds audio codec, bitrate and counts of full dialogue and signs or songs tracks to the versioned quality evidence. Retain reviewed decisions during migration. Ignore older quality results and refresh them with algorithm 5 on the next analysis. Sample five centered native-resolution 128 × 96 crops at 15%, 32%, 50%, 68% and 85%. Reject low-contrast frames. Estimate detail from edge strength, noise from residuals in flat areas and blocking from excess changes across eight-pixel boundaries. The displayed values are relative indicators. Compare at least three usable samples per copy. A softer higher-resolution picture can indicate an upscale. Resolution and file size alone give no advantage.

**Advice.** Require confirmed comparable footage. Hold conflicts, missing or ambiguous tracks, competing picture and sound advantages, and potential loss of English or forced subtitles for review. For labelled normal English tracks prefer six channels, then stereo, then other layouts. Compare bitrate only when both rates are known for comparable tracks of the same codec. Ignore marked commentary, effects-only and descriptive audio. Check explicitly labelled English full dialogue and signs or songs coverage separately from total and forced counts. Better sound can favor a copy when pictures are comparable. These heuristics cannot verify language, semantic subtitle coverage or source mastering. Keep non-English and exception cases for individual review. Revalidate the displayed evidence before saving a preference. No choice replaces media.

### Product design and further comparison work

**Initial discovery.** Stream relative names, sizes and last-write timestamps from configured Source, Plex and Quarantine roots without reading file contents. Exclude temporary work, apply global and local rules, skip reparse points and distinguish incomplete, canceled and unavailable roots. Age alone does not prove download completion. No observation or absence authorizes a filesystem change.

**Phase 2 inventory.** Upgrade validated versions 1 and 2 to version 3 transactionally. Store the latest pass per configured root and retain file revisions and location history independently of the activity log. Discovery workers use the configured global and per-server scan limits with a ceiling of 32 workers. Serialize database writes. Commit observations and completed subtree checkpoints together in batches of up to 128 files or 64 directories. Store recent observations as waiting. Do not promote a file to processing based on age.

**Scheduling and restart.** Poll enabled Source and Plex schedules at startup and approximately every 15 seconds while idle. Zero minutes disables scheduling. A root without a prior pass is due immediately when scheduled. Measure the next interval from completion. Coalesce overdue work and retry unavailable or incomplete locations after the configured delay. Resume interrupted scans automatically and leave user-paused work paused. Revisit unfinished directories, deduplicate observations for the same pass and skip committed subtrees. Changed exclusions or stability settings invalidate the checkpoint. When a previously scanned root resolves to a different location, hold updates pending correction.

**Absence and scope.** Only an uninterrupted complete traversal can flag unseen, included entries as missing candidates. Never remove a record on this evidence alone. Keep reviewed decisions intact. Summaries and CSV exports cover the latest results per root. Identification, duplicate assessment and estimates of reclaimable space need separate analysis.

**Identity and safety.** Pin the resolved location before committing the first observation. Recheck it at batch boundaries. Keep reparse points out of traversal and retain records under skipped paths. A skipped link alone is not a retryable access failure. Use Windows volume, file index and creation time with the server name for remote paths. Use change time, size, write time and SHA-256 to validate revisions. Restart the waiting interval from the observation of a change. Full scans verify eligible content again. Replacements get a fresh inventory ID. A confirmed relocation requires an absent prior entry, a unique matching physical identity, single-link evidence and compatible revision data. Preserve the original ID and record the path. A checksum alone leaves the match for review.

**Progress and budgets.** Keep the prior work estimate, elapsed scan time and committed sightings across interruptions. Show an estimating state when remaining work cannot be inferred. Apply cooperative CPU pacing to discovery workers. Share a network read budget across workers, with per-server budgets and local-time overrides. Charge content reads by requested bytes and metadata requests by an estimate. Transport overhead and other processes are outside the scan budget.

**Review and history.** Finalize confirmed moves and completed summaries together. Resume an interrupted finalization. Preserve per-pass summaries and details beyond activity-log cleanup. Expose current missing candidates and errors separately from older findings. Search location history by path fragment.

**Scan sequence.** Prefer basic inventory to expensive analysis. Resolve overlapping mapped and UNC locations, apply exclusions, record reachability and check the stability interval. The default is ten minutes unchanged. An active download remains ineligible even when an individual file looks stable. Reuse results only for unchanged inputs and applicable analysis settings. Schedule visual work separately with its own pause control.

**Title matching.** Retain the raw filename. Extract candidate series, year, episode tokens, alternate titles and edition text without discarding the original evidence. Query cached and then available providers. Prefer TMDB for movies and TheTVDB aired order for television. Conflicting evidence always triggers review. A supplied provider ID is an explicit correction. Never suggest previously rejected candidates for the same unchanged file unless the reviewer requests reconsideration.

Use measured outcomes from labeled examples to calibrate confidence. Inputs include agreement on title, year, numbering, episode duration and alternate titles. Keep missing evidence distinct from contradicting evidence. A filename similarity score alone is insufficient to establish calibrated confidence.

| Decision | Default bands | Exceptions |
|---|---|---|
| Title | At least 95% accept, 80% to below 95% recommend, 50% to below 80% offer candidates, below 50% Unidentified | Manual verification is authoritative. Conflicts override automatic acceptance. |
| Visual comparison | At least 99% eligible for batch quarantine review, 95% to below 99% probable, 85% to below 95% possible, below 85% insufficient | Probable and possible require individual review. No comparison authorizes automatic removal. |

**Visual evidence.** Compare exact full-file SHA-256 values when available. For nonidentical files, retrieve candidates using content identity, duration range and shared visual samples across the timeline. Include a visual retrieval path independent of title so mislabeled copies can still match. Compare aligned scene sequences at several positions, discount shared logos, black frames and recurring intros, then examine gaps and order changes. Surface coverage, unmatched intervals and edition clues alongside matched examples. A shared intro without supporting body footage cannot establish a duplicate. Protect reviewed distinct pairs until a revision changes.

**Quality.** Rank only comparable editions. Explain differences in picture detail, compression, noise, genuine resolution, audio and required subtitles. Flag possible upscales. A higher-quality recommendation does not replace the existing file. For combining sources, require explicit approval, compatible scene order and final synchronization checks. A confident constant audio offset can be corrected. Drift suspends work, missing scenes reject the combination and failure offers the best single source.

**Service limits.** Check credential presence without logging values. Cache successful lookups without secrets. Retry transient failures up to three times with increasing waits and provider instructions, then leave unresolved work pending. Suspend an affected connection on authentication failure. Optional OpenRouter starts disabled, requires model selection and receives only a filename and relevant identification facts. Reserve estimated cost against the remaining monthly allowance before concurrent submissions. Defer requests if the cost cannot be bounded. Show spend, warn at 80% and stop at the configured limit ($5 default). Revisit unresolved work after reset. No model suggestion can authorize a write.

### Phase 6 reconciliation and staging previews

**Dry Run safeguards.** Reject media roots that would contain portable or fallback settings, the open database or its active backup folder. A pending location change does not release those paths. Restart with separate storage before reusing an old folder.

**Inputs.** Use the completed inventory within the current scan scope. Prefer verified provider identities and otherwise require accepted title evidence. Match TMDB movies by ID and edition, and TheTVDB series by ID, season and aired episode. Preserve explicit episode numbers in a shared source. Check each Plex drive revision and match it to a server part by path and provider identity. Expand mapped drive paths when possible. Keep edition labels even after technical tags and episode numbers. On disagreement, hold both affected provider identities for review by edition and episode. Use title fallback only for missing identifiers. Unmatched server paths remain visible for review. An unavailable drive or incomplete server response defers staging decisions.

**Plex.** Read section metadata and paginated movie, show and episode results using the [Plex Media Server API](https://developer.plex.tv/pms/). Join episodes to series by rating key. Keep server results in memory for the current check. Use the token in the request header, disable redirects and restrict HTTP to loopback. Other hosts require HTTPS. Retry transient Plex reads up to three times with increasing waits and honor server retry delays. Suspend rejected credentials across requests. Do not replay refresh commands on failure. A manual refresh requires confirmation. During a live coverage check, group disk-only discoveries into one refresh request per movie or TV section. Wait for a subsequent check before changing verification status.

**Review.** Group rows by movie or series and season. Display individual physical copies, source duplicates, discrepancies and quality guidance. Resolve spelling and file naming before submission. A shared source has one staging path and a separate selection per required episode. Check for competing sources and target collisions across both submitted and previously saved plans. Block changed evidence before saving. Record simulations only in Dry Run.

**Persistence.** Schema 10 adds staging proposals, season totals and Plex connection health. Store selected drafts separately from saved simulations. Match each selection by source file, revision, identity, physical stamp, status and proposed path. Retain the source root and path. Record the reviewed subset and its simulated activity in one transaction. Recheck source revisions and the actual edited destination before restoring drafts. Mark stale selections for review. Stop checks between files and during retry waits without publishing incomplete coverage. Recheck server coverage to resume selections after restart. Phase 6 simulations remain separate from Phase 7 execution.

## 6. Approval, execution and recovery

Every proposal carries the original path, current revision, desired destination, selected tracks, expected files, affected originals and approval scope. Reviewers may submit any eligible subset. Display blocking reasons on individual rows. Keep unrelated items moving.

| Situation | Required behavior |
|---|---|
| Dry Run | Persist proposed actions and review decisions in application data. Block media changes, output encodes and automatic Plex refreshes. Allow explicitly requested Plex refreshes. |
| Switch to live mode | Confirm the change, revalidate the selected plan and request fresh execution approval for simulated approvals. |
| Individual decisions | Require separate approval for directory renames, replacements, source combinations, uncertain identifications and probable or possible duplicates. |
| Batch decisions | Admit standard renames, approved quarantine candidates, restores and encodes. Show count and expected space for reviewed permanent deletions. |
| Changed input or target | Invalidate affected approvals and return changed actions for review. Require fresh approval before execution. |
| Explicit automatic cleanup | Test the exact category and all prerequisites again immediately before deletion. Exclusions, protected roots and Dry Run override cleanup. |

**Proposed mode transition.** When switching into Dry Run while a write is active, stop dispatching new writes and show the outstanding work. Offer to wait or safely interrupt. Show Dry Run as active only when media writes have stopped. Recheck mode before each new operation, retry and cleanup.

**File transfer lifecycle.** Record intent first. Validate identity, complete target path and permissions, then reserve capacity accounting for concurrent jobs and the configured reserve (10 GB by default). Write to a unique temporary destination. Never overwrite an unrelated file. Recheck the input revision before accepting a result. Compare full-file SHA-256 on network and cross-physical-drive transfers. Verify interrupted same-drive copies as well. Publish only verified outputs, confirm their final locations and only then retire the source of an approved move. A same-volume rename requires identity and destination checks.

**Recovery.** Reconcile attempts with disk state after restart. A partial copy is never a completed output. Resume only if the original is unchanged and the partial copy belongs to this attempt. A checksum mismatch restarts from the beginning within the shared three-retry limit. Preserve the source and seek intervention after exhaustion. If a verified destination and source both remain after interruption, reconcile the recorded action before any source removal. If uncertain, stop that item for review. Retry offline drives every five minutes by default. Resume low-space work only after the reserve is satisfied.

**Staging moves.** On approval, move source media to TV Destination or Movie Destination using the transfer lifecycle above. Record the source drive identifier and original path before starting. Preserve that identity when the current path changes. For same-volume moves verify the rename. For moves requiring a copy verify the destination before removing the source. Reconcile an interrupted move before submitting the staged file for processing.

**Temporary file cleanup.** Outside Dry Run, automatically remove a partial transfer or incomplete encode only if it cannot safely resume, the producing job has stopped, every original is intact and the job record positively identifies the temporary file. Recheck file identity immediately before deletion and log the result. A matching filename alone is insufficient. If ownership or source integrity is uncertain, retain the file for review.

### Phase 7 staging implementation

Schema 11 introduced a transfer per physical source with separate records for the selected episodes or edition. Each transfer retains the original root, physical identifier, revision, source path, destination volume and path, SHA-256 digest, temporary file ownership and failure count. Migration preserves version 10 staging proposals without promoting them to approvals. Restored backups cannot reactivate pending approvals.

Schema 12 adds a destination directory identity and a cache of successful media checks by SHA-256. Older pending moves require fresh review. Record the nearest existing destination ancestor at approval and hold it open during execution. Check its volume, file index and creation time. Record the final directory identity after creating any missing folders. Block changed folders and reparse points. A fresh review of an older published file can establish its missing folder identity. The published file must still match its recorded physical identity and full digest.

Keep Live and Dry Run drafts under separate keys. Restore only matching revisions and unoccupied destinations after a new coverage check. A draft carries no permission to move a file. If a database task is running when Dry Run starts, block live execution, then revoke stored approvals when the writer becomes available. Require successful revocation before allowing Live mode again.

For files in the parent of the configured temporary work folder, inspect temporary names without opening their contents. Ignore case and common filename separators. Hold matching work, uncertain associations, inaccessible folders and links for review. Repeat the check before retiring an original. Use FFprobe to check stream information and duration, then FFmpeg to decode brief samples near the start and at 90 percent. A missing audio track requires explicit silent-content confirmation. Sampling does not establish whole-file playability. Cache successful checks only. Revalidate the actual source digest before moving.

The desktop worker serializes transfers. Before dispatch it checks current Plex coverage and inventory evidence. The transfer engine checks the approved source under a handle that denies other writers and replacement. It rejects reparse points, multiple links, changed identities and occupied destinations. A local same-volume move uses a non-replacing handle rename. Other moves use a unique temporary file with its identity recorded before copying. Capacity checks account for an owned partial and the configured reserve. SHA-256 covers the entire source, copied file and reopened final destination. Source removal uses the original handle only after successful publication and verification.

The journal distinguishes approved, waiting, review and staged files. A verified move updates path history, removes the old location from available inventory and writes actual Activity in one transaction. On recovery, reconcile any already published file by identity and digest. If both copies remain, revalidate the original before retiring it. Offline or low-space waits do not consume the three retries. Stop and withdrawal revoke pending approvals. On exit, interrupted transfers remain eligible for revalidation on the next live startup. A temporary sharing violation waits without consuming retries. If a partial disappears from the verified folder, discard the stale reference and restart within the retry budget. A fresh approval skips missing partials. Preserve unowned files. After withdrawal, an explicit published-file review authorizes only that journal entry. Verify the final file alone when the original is gone. When the original remains, recheck both copies and current coverage before retirement. A failed review cannot authorize a later automatic retry.

## 7. Encoding, track selection and delivery

### Phase 9 implementation

Schema 15 adds an ordered preview queue and a pause flag. Migrate saved Planned staging selections, excluding drafts, live approvals, rejected and deferred rows. Key previews by the existing file revision and episode or edition identity. Save per-job language and content preferences. Preserve the original staging selection when a user removes a preview. Reordering and preflight publication use separate atomic transactions. Record changes as simulations.

Schema 16 moves confirmed no-dialogue exceptions from individual previews to the provider, title ID, edition, season and episode identity. Migration preserves existing positive confirmations, queue order, options and pause state. Discard results computed with earlier rules. Removing a preview leaves the exception intact. A change in identity requires a separate confirmation. The exception can be revoked and never grants execution approval.

Record relevant preset, tool, destination, source and identification settings in the same transaction as the preflight results. Compare the saved values during startup and settings updates. Invalidate results when these settings change. A tool or preset replaced in place without changing its configured path or name still requires a fresh check.

The Encoding page runs local preflight on demand in Dry Run. Compare current source identity, revision, path and proposed staging name with saved evidence. FFprobe reads each distinct source once per run. Check output naming, existing files, queue collisions, configured reserve and tool availability. Changes to relevant settings, queue composition or track options invalidate saved results. Preflight uses the saved Plex decision and cannot establish current server coverage.

Preview the eligible operation subject to review. Track numbers refer to input stream indices. Prefer embedded tracks and show matching external candidates only for unmet requirements. Require review of external language, coverage and synchronization. A suffix cannot establish suitability. Preserve the selected episode's position in the entire source when showing fade intervals. Show manual review for actual cut times, uncertain tracks, effective preset options and unverified compatibility. The application never runs HandBrakeCLI or a media writer from this queue.

Decode escaped FFprobe compact fields before classifying stream labels. Check language codes against Windows locale data and common bibliographic aliases. Unrecognized codes require review. Reject conflicting subtitle coverage evidence and keep anime forced translations selectable without overriding the Signs and Songs default. For MP4 pass-through require a matching extension and a recognized MP4 major brand. A shared QuickTime demuxer name alone is insufficient.

**Phase 9 validation.** All 15 Release tests passed with the synthetic FFprobe check enabled. The desktop test opened a populated queue, ran preflight, paused the queue and verified the saved preference and source timestamp. No staging or output folder appeared in the preview fixture. Additional comparison and playback checks passed with generated media. No production library or live provider was used. After the seven corrections the full suite passed again. Real FFprobe checks used synthetic files with an escaped commentary label and MOV and MP4 containers. The Dry Run audit compared directory entries, file SHA-256 values and modification times before and after preview operations, including cancellation. The deliberate source revision used for rescan testing had its own baseline. Simulated events remained separate from live transfers.

### Phase 10 Dry Run validation

Settings version 3 adds an optional UTF-8 HandBrake preset export path. Earlier versions open with the field blank. The queue reads a bounded export on each run and requires one exact preset name across folders. Check the H.264 encoder, Level 4.1, wrapper, size limits, upscaling, SD crop policy, audio encoder and subtitle burn settings. Missing or ambiguous evidence requires review. Accept mp4 and mkv with or without the av_ prefix. Require explicit disabled subtitle burn controls and a disabled foreign audio search flag. Inspect SubtitleAddForeignAudioSearch and the legacy SubtitleForeignAudioSearch spelling when present. Conflicting flags or automatic foreign subtitle addition require review. HandBrakeCLI is never launched. Only a future execution check can confirm effective output options.

Use the selected stream indices for validation. Compare codecs, sampled pixel format, channel information, target wrapper and available stream durations. Missing audio duration, missing stream start times, audio length differences over one second or start offsets over 100 ms prompt review. Compare signed stream starts directly to allow a shared nonzero origin. Check mixdown, sample rate and encoder compatibility. Inspect the automatic passthrough mask or requested codec and fallback encoder. Passthrough always needs confirmation. For each selected subtitle stream, inspect packet starts and durations relative to the program start. Flag missing, unordered or out-of-range timestamps, cues crossing the proposed boundaries and intervals containing no cues. A single matching external candidate is checked against its own timeline. When cuts are unresolved, check only source timestamp validity and explicitly leave episode coverage unverified. Review language and synchronization separately.

For television, decode locally with FFmpeg once per distinct source and capture frame timestamps and average luma on standard output. Use an initial 8-bit luma threshold of 22 on a reduced frame. Require one more black interval than the number of episodes and map using the original episode position. Propose half a second of black when available or the darkest observed frame otherwise. An incomplete decode, extra transitions or invalid interval needs review. Suppress proposed cuts when adjacent frames are separated by more than the greater of 500 ms and six average frame periods. Use 500 ms when the average rate is unknown. Long intentional stills can also trigger this review. Even a plausible interval remains a candidate for story review. The threshold and duration tolerances are implementation assumptions for validation.

For each output, use the greater of input bytes and available average bitrate estimates for the source duration, then include external subtitle bytes and a 10% allowance. Aggregate by output volume, use the lowest observed available capacity and preserve the configured reserve. This deliberately budgets an entire input per selected episode. Constant quality, variable bitrate and changing quotas make the estimates uncertain. For average bitrate, retain known components and flag missing or invalid rates. Constant quality uses a source-based estimate. Unknown rate control, missing profiles and uncertain output bitrates also require review. Mark totals containing incomplete estimates as unverified for every job on that volume. No disk allocation occurs.

Publish results in the existing simulated queue transaction. Cancellation discards incomplete checks. Reuse the previous schema and invalidate earlier preview results when the revised Phase 10 planning context is first loaded.

### Phase 11 isolated synthetic processing

An opt-in CTest executable creates a unique directory under the local build root. The only command arguments are the installed tool paths. It generates its own sources, presets and expected results. No desktop code can invoke the fixture runner. Planning uses the existing Dry Run logic in memory. The separate test harness executes only its fixed scenarios and checks the plan against independent expectations. Neither a database nor a user profile supplies jobs.

Keep directory handles open while using the build path and private run directories. Validate the directory identities and reject reparse points, unexpected descendants and paths outside the build tree. Create each new directory separately and never replace an existing output. Each job uses its own preset files. Test the same preset name on two episodes from one generated source. Determine movie grouping from distinct editions for the same title. A standalone colorized copy retains the primary filename and its edition note.

For pass-through and remux, copy packets and write the planned metadata. For SD, UHD and both episodes of a two-episode source, export and import isolated software H.264 Level 4.1 presets. Explicitly clear the obsolete auto-crop flag in generated exports when it conflicts with no-crop mode. Use the preset's first-track selection for the single generated AAC soundtrack. Disable subtitle selection and burning in HandBrake. Mux only the selected episode's shifted forced subtitle packets as a separate MKV track. Verify both default and forced dispositions directly. A title suggesting forced subtitles is insufficient.

Before publication, require successful tool exits, full audio/video decode, expected dimensions, format, track properties, metadata, start offsets within 100 ms and durations within 250 ms. Use packet timing when Matroska omits audio duration. Check copied stream SHA-256 hashes before and after muxing. For these fixed 10 fps fixtures, check the decoded frame count, each timestamp and each frame duration including the last frame. Allow 3 ms of rounding error. Check the first and last five frames for black. The first episode has a gray picture and 400 Hz tone. The second has a white picture and 800 Hz tone. Check luma throughout and count audio zero crossings in five central one-second windows. Compare each cue's text and timing and inspect a solid frame during the cue for burn-in. These checks are specific to the generated fixtures. Recheck source identity and hash. Publish only verified candidates with a non-replacing move inside the run directory. Keep failed work for diagnosis and try the remaining scenarios.

### Phase 12 synthetic track selection and timing

Run a separate opt-in test using the isolated Phase 11 directory and tool controls. Identify soundtracks by distinct generated frequencies. Check the planned absolute stream index, then copy just the selected audio and video into a temporary container. HandBrake receives a single soundtrack and the generated preset controls its encoding. Check AAC, channel count and language before muxing. Restore the selected language when replacing metadata and verify the decoded tone again in the final file.

Keep the planned embedded default separate from the input default flag. Map embedded streams by absolute source index. Add the sidecar as a separate mux input. For non-English anime lacking embedded dialogue, keep embedded Signs and Songs selectable and default only the external English dialogue track. Test embedded preference, selectable external SRT, WebVTT conversion, SDH fallback and the anime rules in section 10. Before creating the selected-stream intermediate, require a known generated sidecar, its original digest, the expected review reason, and both ordered cues. Match each decoded single-line SRT record to its own sequence number, text, start and end and compare with FFprobe packet timing. Allow 100 ms against the known fixture schedule. Repeat on the finished file and check actual default, forced and hearing-impaired dispositions independently of labels. Inspect the white frames for burn-in. Leave missing, ambiguous and out-of-range matches unresolved.

For the six-second variable-rate fixture use three seconds at 10 fps followed by three at 20 fps. The generated preset limits peak frame rate to 20 fps. Check all 90 source and output presentation timestamps against that schedule, including the transition, and verify the end of the last frame. The synthetic timing checks do not establish synchronization on arbitrary production material.

### Phase 13 isolated format and continuity checks

Use the same isolated tool environment and directory protections as Phase 11. Compare every decoded frame with a known presentation schedule, allowing for container timestamp rounding. Test SD preservation, 720p and 1080p and retain the existing 4K downscale check. Confirm six distinct speaker signals after importing a generated 5.1 preset.

For each generated TV interval check the planned fade pair, two ordered scene markers, the episode tone and the timed caption. Verify half a second of black at each end when available. For the 300 ms fades check the darkest frame and the resulting boundary frames. Before trimming the single episode, compare all discarded frames against the known opening and credit images. Hold unexpected material even when the fade count agrees. Bound the output of subtitle extraction to the edited duration. An input time limit alone can allow FFmpeg to include later cues during ASS conversion. Keep unexpected fades and cold opening warnings visible in preflight.

For the generated movie pair, bind a simulated approval to both source digests. Check the edition and full picture sequence before comparing four audio markers with their corresponding flashes. Correct only the consistent measured delay in the generated soundtrack. Preserve the independently aligned subtitle clock. Verify the final media, metadata and both input digests before accepting the result. The fixture timing tolerances apply only to these generated signals.

Measure spatial brightness and colour on an 8×8 grid for each generated movie frame. Compare the moving marker, background and flashes with the fixture schedule. Decode both stereo channels and check amplitude and frequency in successive 100 ms windows. For the English movie requiring translations, require a confirmed forced donor flag and the planner's selection before combining. Preserve the flag through conversion. Compare each complete subtitle record with independently probed packet times, expected text and its position in the sequence. Ignore only empty two-byte timed text packets in the generated MP4.

### Phase 14 isolated desktop queue

Restart requires both the saved execution mode and a valid sandbox execution permit. The permit is a private marker in the queue directory. Revoke it before saving Dry Run so a failed SQLite write cannot revive an old approval. On restart without a permit, return pending jobs to review. A permit alone never authorizes a job. Existing queues from builds without permits reopen in Dry Run.

A paused job whose worker was interrupted stays on hold until explicitly resumed, independently of the queue pause. Run input and output probes through the same supervised child process path as the encoder. Check the combined reservation before starting tools, during processing and before publication. Only a confirmed capacity wait may automatically retry an encode. Retain verification and tool failures for review even when storage is low. Group concurrent errors in the desktop notification and keep individual details on the affected rows.

Build a second version of the native shell only when testing and synthetic processing are enabled. Use the Encoding workspace with the shared planner, preflight, generated presets, tool runner and verified output checks. The normal executable retains only its simulated encoding workflow. No real database, settings, staging plans or directory arguments enter this queue.

The sandbox keeps a separate SQLite checkpoint and event history in the build directory. Generate the sample and its preset only after leaving Dry Run. Each generated movie has a unique numeric identifier. Review and approve each job independently. Recheck source and preset hashes, file identity, tool paths and stamps, the destination directory identity and target availability. Pin directories and deny writes to the input and preset during processing. Check the 10 GiB reserve plus a conservative 128 MiB allocation for each concurrent sample. Retry space waits automatically.

The window owns queue transitions. Workers run private tool processes, report stage progress and supervise pause and cancellation. Queue pause drains active encodes. A job pause suspends only its current private tool. An interrupted encode starts over in a fresh attempt directory. An explicit pause survives restart. Switching to Dry Run persists the mode, stops tools and revokes pending approvals. Retain failed attempts in the private workspace for review.

Check the final movie by full decode, frame timing, 720p dimensions, stereo tone, stream properties, metadata and packet comparison. Journal the candidate digest before publishing with a non-overwriting rename. Confirm the final digest before marking success. On restart reconcile a pending publication against that digest. Never remove the staged source. Simulate a one-use 60-second shutdown countdown only after a nonempty verified queue is idle. Recheck outputs before reporting the simulation. No shutdown command runs.

### Full processing workflow

**Planning.** Expand each approved source into the required episode or movie outputs. Choose the least disruptive compliant operation. Pass through compatible streams if no edit is required. Remux container-only changes. Use HandBrakeCLI for required encodes. Apply output metadata and verify even when video streams are copied. Keep original source files unchanged during processing.

| Source | MP4 without retained subtitles | MKV with selectable subtitles |
|---|---|---|
| SD | Profile-720p, preserve dimensions | Profile-720p-Subs, preserve dimensions |
| 720p | Profile-720p | Profile-720p-Subs |
| 1080p or 4K | Profile-1080p | Profile-1080p-Subs |

Target H.264 Level 4.1 and reduce 4K to 1080p. Check the actual preset and effective output options. Disable hardware acceleration by default. If a preset would upscale SD, burn subtitles or otherwise violate a confirmed requirement, hold the job for correction.

**Audio and subtitles.** Select one normal English source track, preferring 5.1, stereo, then other layouts. Break ties by quality. Exclude commentary and descriptive audio. Otherwise prefer the production language and require English dialogue subtitles except for confirmed exceptions. Preserve forced translations on ordinary English productions. Apply the anime defaults and fallback rules in Requirements §10. Prefer embedded tracks, use suitable external sources when required and keep every retained track selectable. Uncertain labels, existing burn-in and suspected timing problems require review.

**Timeline.** Map ordered episode tokens to named intervals. For two episodes with shared opening and closing, fade 1 to fade 2 supplies episode one and fade 2 to fade 3 supplies episode two. Extend the sequence for more episodes. Retain half a second of black at each end when available, otherwise use the darkest frame. Check durations and internal transitions before accepting boundaries. For single episodes preserve cold openings and story material during or after credits. Verify audio, subtitle timing and retained story material across cuts. Route ambiguous cuts to review.

**Queue.** Start with one encode. Reserve resources separately for scanning and encoding. Pausing the queue drains active jobs. An immediate job pause must preserve the active work and be validated against the selected tool. Restore queue state on restart and restart interrupted encodes if continuation is unavailable. Do not misreport a restart as an in-place resume. Keep failed items for review. Optional one-use shutdown waits for verified success and idle scans and operations, with a cancelable 60-second countdown. Recheck eligibility before shutdown.

**Naming and metadata.** Use Requirements §8 as the controlling list of patterns. Preview actual extensions and full paths before approval. Keep the movie theatrical name and year separate. For TV, use the English episode title and its air year. Preserve edition and processing notes, excluding provider IDs and source paths. A single alternative uses the primary filename with its edition note. Distinct editions remain distinct throughout comparison and review.

**Delivery.** Validate playability, expected edited duration, resolution, selected streams, embedded fields and encoder results. Hold verified outputs under Encode Destination in TV or Movie. Final transfer remains separate. No automatic delivery to Plex is proposed. If verification fails, preserve or restore the staging source and continue unaffected jobs.

## 8. Quarantine and deletion decisions

### Phase 15 sandbox

The test build stores quarantine entries and a separate activity history in the sandbox SQLite database. Each source has its own identity, content hash, original and staging locations, destination, reasons, policy and verified evidence. The generated desktop movie originates in staging. Its source label is LAB. Only the test harness supplies simulated inventory snapshots and multiple contributors.

Check the complete expected set before moving any input. Pin output files during entry and verify their recorded digests. For skipped episodes require one satisfactory matching copy per episode in each complete inventory. Journal all contributing paths before the first same-volume rename. Move only the checked file handle without replacement. On an entry failure attempt to return moved inputs to staging. Reconcile pending renames by identity and content before changing records. Preserve ambiguous cases for review. Keep offline and conflicting rows, retry on request and log confirmed restorations separately. There is no permanent deletion command. Cross-volume and live network validation remain deferred.

For the named TV fixtures, parse the original and staged identifications independently. Require matching, unambiguous seasons and episode numbers and exact equality with the planned episode set. Bind the verification result to the source identities and revisions, edition, required keys, output paths and digests. Check that binding again before entry. The desktop uses its verified queue checkpoint. The test harness decodes generated episode and combined media and checks frame timing, picture and tone before issuing its verification result.

Persist the operation identifier, expected member count and contributor IDs alongside entry intents. Confirm the whole group in one transaction. Until then, keep every member unavailable for individual restoration. Recover an unfinished group by checking all locations and identities, then returning moved members to staging. Leave the entire group pending if a member is ambiguous or storage is inaccessible. Do not move files during Dry Run.

A missing or unreadable output suspends verification and cancels simulated shutdown. Retry while enabled. Only a positively observed digest mismatch establishes a changed output. Journal a restored staging identity together with removal of its quarantine row. On reopening, refresh only the change time if the source identity, hash, size, modification time, directories, tools and preset still match. Keep the recovery marker until the queue checkpoint is durable.

### Phase 16 isolated verification

Only the opt-in cleanup test creates a mock library and simulates external placement. Capture the prior file identity before placement and require individual replacement approval against that version. Compare the placed content with the verified output digest. Require exactly one matching mock Plex part with the expected path, section, edition, episode or film, file version and a sufficiently recent observation. Group refresh requests by section through an in-memory transport. Dry Run permits only manual refresh.

Recheck skipped episodes in both inventories. Hold all contributors if any required evidence is uncertain. Lock replacements and retained files before removal, journal each pending action and delete through the checked handle. Confirm absence before retiring a record. Explicit review of indefinite holds binds the selection to the displayed count, recoverable bytes and current mode. A complete scan of an accessible parent can confirm external removal.

Generated download groups model elapsed stability and associated temporary work. Recheck exclusions, file identity and output evidence. Compare extracted selectable subtitle cues with the original and decode the generated MKV. Remove only owned empty leaf directories after successful processing. Dry Run previews make no filesystem changes.

**Evidence freshness.** Bind the simulated movie or series and season identity to the verified plan. Never reduce the latest observation generation for a placement, including when a newer record at the same location conflicts. Ignore unrelated titles at other paths. Track outstanding refreshes by placement, recheck the current disk version and simulated records at dispatch, then group the remaining requests by library section.

**Interrupted removal.** On restart or return from Dry Run, scan the accessible parent directory of each pending removal. Retire the record only after confirmed absence. If the checked file still matches, return it to retained status and invalidate prior confirmation. Leave changed, locked or inaccessible files pending for review. Recovery never replays a deletion.

**Source associations.** Check the temporary subtree against both the download manifest and filename evidence. Unclassified work blocks automatic cleanup. Capture the approved fixture artwork paths and revisions alongside the verified output and subtitle. A shared group label alone cannot authorize removal of later or unrelated artwork.

### Production policy

For identified media, use `<Type>\<Reason>\<SourceID>` below the quarantine root, followed by the series and season for TV. Use `Unidentified\<SourceID>` for unknown media types. The source identifier refers to the original drive or share even after staging. Use a stable local label that does not expose a server address. Keep the original source path and pre-quarantine path distinct. Failed processing returns the input to its staging location.

| Evidence | Outcome |
|---|---|
| All episodes already verified, no output made | Offer Existing in Plex quarantine. Require explicit approval for deletion. |
| New outputs verified, skipped episodes confirmed against both inventories | Move staging originals to Encoded Originals. Protect every contributing original. |
| Replacement only matches an old title or path | Retain originals. Require review if the specific new file cannot be established. |
| Every required new output confirmed on disk and recognized in Plex | Permit automatic cleanup of eligible Encoded Originals in live mode. |
| Offline share, incomplete scan, mismatch or missing verification | Keep affected records and files pending. No inference of successful removal. |
| Approved duplicate or unplayable item | Place under the primary reason and preserve all reasons. No expiry-based media deletion. |

For an externally moved replacement, compare the expected final file digest with the observed file and confirm that the current Plex media entry represents that version. A digest on disk alone cannot establish Plex recognition. If Plex information is stale or ambiguous, suspend removal. Group refresh requests during live operation. A refresh request alone proves nothing about the output.

**Example.** Episodes 1 and 3 are satisfactory in both Plex and the filesystem inventory. Episode 2 needs encoding. Verify episode 2 before moving the source to TV under Encoded Originals. Hold it until the specific episode 2 output is verified in both places. If episode 3 was never verified because a share disconnected, the original stays in staging until that check succeeds.

Preserve series and season context, route unknown types to Unidentified and suffix collisions only on quarantine entry. Restoring uses the original name and location unless the user chooses an alternative. Pause conflicts, defer unavailable roots and recreate confirmed missing directories on accessible roots. Confirm removal before deleting the quarantine file record. Keep the separate 30-day event log.

Source cleanup follows §13 of the requirements. Protect excluded subtrees and configured roots. Never equate a stable recovery file with a completed download. Simulated cleanup has no media side effects.

**Download handling**

| Observation | Required behavior |
|---|---|
| File inside the configured temporary work directory | Exclude the subtree from media scans, monitoring and cleanup. Permit a read-only check for associated temporary files only. |
| Download remaining in the root | Confirm that its files stayed unchanged for the configured interval and that no associated temporary files remain. Check each download independently. If the temporary location is inaccessible or association is uncertain, defer cleanup. |
| Stable media in the download root | Run normal integrity analysis even after failed PAR verification. If media passes despite a PAR failure, obtain user approval before processing. |
| Download moved to another configured source directory | Treat the download as complete after the stability interval. Reconcile the move and apply normal integrity and approval rules. |
| .NZB, .PAR or .PAR2 in the download root | Automatically delete in live mode after download completion and stability. A failed PAR check does not prevent cleanup. Never clean an active download or excluded subtree. |

## 9. Validation plan

See the README for Phase 1 and Phase 2 checks. Full media acceptance testing remains pending. Use isolated synthetic media, known expected outcomes and simulated services. Keep calibration examples separate from the representative acceptance set. Include a mix of repetitive intros, short cartoons, edits, altered titles, legitimate duplicate encodes, language exceptions and episode numbering conflicts.

| Case | Evidence required for acceptance |
|---|---|
| Initial startup and themes | Light on first run, Dark selectable and persisted. Verify contrast, focus, scaling, selection retention and visible mode in both themes. |
| Diacritics | Composed and decomposed spellings prompt correctly. Keep, replace, edit and defer respect approval. Two proposed names converging on the same destination cannot overwrite it. |
| Storage isolation | Simulate the test volume offline or replaced, overlapping roots, excluded folders, insufficient space and long paths. No fallback to live roots. |
| Dry Run | Compare media directory trees, contents and metadata before and after all operations. Zero media changes. Confirm saved decisions, no completed simulation and fresh live approvals. |
| Identification | Correct automatically accepted titles divided by all automatically accepted titles must be at least 99%. Report counts and review coverage. No accepted examples means insufficient evidence. |
| Duplicate detection | Zero false positives in the high-confidence set. Include known positive pairs and visually similar negatives. Report missed duplicates and total classified pairs so an empty result cannot masquerade as success. |
| Encoding and recovery | Check all presets and wrapper cases, SD dimensions, trimming, multi-output failure, track selection and sync, metadata round trips, active pause, recovery and failed-job isolation. |
| Quarantine | Exercise every row in §8 plus stale Plex entries, unresolved moves, ambiguous replacements, manual and external removals, protected sidecars and conflicting restores. No premature deletion. |
| Network and outages | Interrupt transfers at different stages, corrupt a partial file and disconnect a share. Check full-file verification, retry limits and preservation of sources. Simulate service rate limits and budget exhaustion. |
| Database and restart | Simulate corruption and interrupted jobs. Check backup rotation, explicit restoration, imports, protected choices, pending approvals and recovery of prior queue state. |
| Instance and approval checks | Open the same database through two paths. Verify only one instance runs. Change an approved input and verify execution stops for fresh review. |
| Staging and cleanup | Test same-volume and cross-drive staging, matching filenames from different sources, interrupted moves and partial encodes. Preserve unowned files, resumable work and partials with missing or changed originals. Verify zero cleanup in Dry Run. |
| Capacity | Simulate a large inventory. Record first-pass and incremental LAN throughput, UI response, storage consumption and network use. Set the minimum LAN speed after measurement. |

The formal report should identify test data, versions, settings, expected and observed results, failures, corrective actions and retest evidence. Document and resolve every failed acceptance test before production deployment. Require explicit authorization for production access after successful testing. All destructive-operation safeguards must pass before production changes.

### Phase 17 local integration checks

The [workflow coverage table](WORK_FLOWS.md#phase-17-local-workflow-review) separates desktop features, isolated tests and missing integration. The opt-in workflow test subscribes to local directory changes and drives the existing scan, identification, coverage, preview, persistence and CSV paths. Simulated Plex failures use an injected transport. Manual refresh requires Dry Run and confirmation. Automatic grouped refresh requires normal operation. Enforce this at the command and request boundaries.

The simulated OpenRouter allowance uses integer millionths of a dollar. Serialize reservations against the available monthly amount. Keep unsettled charges in the original month, warn once when actual spending reaches 80 percent and recheck unresolved work after reset. Only the filename enters the simulated request. No model response can authorize a transfer. The fixture clock and in-memory ledger are test inputs, not a persistent billing service.

Initialize the first month before displaying the balance. Under the same lock, apply the configured cap before each reservation and before resuming paused titles in a new month. A lower cap preserves existing charges and commitments. Show zero available if their total meets or exceeds the cap. Settle late charges under the original month's cap.

Plex checks return a status code that selects a fixed diagnostic. Transport bodies and exception text cannot supply the message. Check the coverage display, persisted failure details and both CSV exports with synthetic markers. Separately compare the desktop's missing-credentials message to the recorded failure after closing the window.

**Local validation.** All 24 x64 Release tests passed. The desktop test cancelled the Dry Run refresh prompt and confirmed the live screen omitted it. The provider test rejected a manual live request without invoking its transport. A separate check of three workflow runs found unchanged generated source contents, no staging directory and an empty library. A production-only build excluded the synthetic targets. Both desktop binaries passed the test-marker checks and the sandbox rejected an external input argument. These results apply only to local synthetic workloads.

**Phase 17 corrective validation.** All 24 Release tests passed after the corrections. Three fresh Dry Run audits checked the ten expected generated files per run, an empty library, absence of staging and separate CSV contents. The production isolation audit passed again. In a disposable build the unchanged control passed and six separate fault cases failed as expected. These covered an uninitialized balance, stale caps at reservation and reset, a missed scan and marker disclosure in displayed or recorded text.

### Phase 8 initial validation

Keep source copies and Plex fixtures separate. Preserve original filenames, extensions and relevant parent directories. Skip links, active downloads and inaccessible or changing inputs. Verify a complete SHA-256 match before publishing each copy. Retain source and destination mapping, size, digest, observed tracks, sample categories and review status privately. Avoid importing production settings or credentials.

Use an isolated database for offline full and incremental scans. Compare inventory counts and hashes to the private manifest. Check for unexpected changes to the copied media during Dry Run. Treat path-based labels as provisional until independently verified. Record unusual naming, multiple episodes, edition distinctions and suspected duplicate pairs for review.

Schema 13 adds playback review holds by digest and manual aired numbering by file identity. Invalidate older visual evidence on reanalysis. Retry an incomplete timeline once, then flag any remaining failure for playback review. Exclude held copies from preferred-copy selection and staging. Require complete new sampling to clear a hold. Refresh holds before scoring the current batch.

For aligned videos of similar duration with varied matches across all four quarters, discount low-detail positions in a secondary review score. Keep the minimum of 16 matches and eight distinct patterns. Cap the secondary score at 94. It cannot provide the timeline proof required for high confidence or a quality ranking. Keep the original comparison path when the speed adjustment below does not apply.

Schema 14 stores average video frame rate in thousandths of a frame per second alongside each cached visual sample. Reanalyze entries missing the new rate record. Unknown or invalid rates disable speed adjustment.

For videos at least one minute long, consider speed changes when runtimes differ by 1–10% and the duration × frame-rate products agree within 0.1%. Require at least 16 aligned retrieval samples with eight distinct patterns per copy and evidence in every quarter. Compare the independent timelines at corresponding fractions of runtime, allowing at most one neighbouring sample. Require varied scenes, at least 75% agreement per quarter and 85% overall, and reject a run of more than six misses. Cap this evidence at 94 and apply the configured thresholds. A speed-adjusted match cannot certify continuity or recommend a preferred copy. Show both rates and the runtime difference for manual review.

Check migration, retries, identification, decision persistence and review controls on isolated data. Keep results from user-labelled calibration examples distinct from independent acceptance evidence.

### Items to validate before relying on the design

- Check installed tool support for immediate pause, selected preset import, timing precision, subtitle defaults and metadata preservation. Fit each tool to its supported role. Flag unsupported operations instead of silently changing the output.
- Confirm whether Plex exposes enough evidence to distinguish replacement versions in the user's environment. Until established, unresolved replacements remain protected.
- Validate with synthetic downloads. Hold cleanup for unstable files, stable files with associated temporary work, or an inconclusive check. Confirm eligibility for stable files with only unrelated temporary work, including failed PAR verification. Test the separate rule for moves to other source directories.
- Final Plex placement and backup procedures remain deferred. This design does not change existing backup procedures.

### Technical references

- [Windows Unicode normalization](https://learn.microsoft.com/en-us/windows/win32/intl/using-unicode-normalization-to-represent-strings) covers composed and decomposed forms used in name review.
- [SQLite journal limitations](https://sqlite.org/wal.html) and [online backups](https://sqlite.org/backup.html) inform local inventory and snapshot handling.
- [HandBrake CLI reference](https://handbrake.fr/docs/en/latest/cli/command-line-reference.html) and [FFprobe documentation](https://ffmpeg.org/ffprobe.html) inform the proposed tool roles. Installed builds and presets still require validation.
