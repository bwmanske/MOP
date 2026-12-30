# MediaOrganizer — Decisions and assumptions

Baseline: 2026-12-20. This log records the requirements discussion, not a technical design. When a later user decision conflicts with an earlier proposal, the later decision wins.

## Confirmed by the user

| Topic | Decision |
|---|---|
| Scope | Reconcile large movie and TV collections across vetted Plex libraries and incoming media. |
| Duplicates | Same visual content, independently of resolution, filename, bitrate or container; conservative matching |
| Review | Group TV by series and season and movies by title with all copies and editions. Submit any number of selected items independently. Existing approval rules, including manual directory rename verification, still apply. |
| Review progress | Automatically save incomplete reviews across restarts. Keep deferred items in a separate category. |
| Review tools | Default to the Windows player association for external playback and allow another player in Settings. Provide embedded previews at several points and open containing directories in Windows Explorer. |
| Video comparison | Provide synchronized side-by-side playback, manual timing adjustments, frame-by-frame stepping and audio switching. Show resolution, bitrate, codec, file size, duration, audio and subtitles for each copy. Allow preferred-copy selection from the comparison screen. |
| Manual identification | Search metadata by title and optional release year. Offer to extend a corrected series identification to other matching episodes and seasons with user approval. |
| Review filters | Filter pending items by action type, confidence level, source location and potential storage savings. |
| Technology | Native Windows C++17 / CMake / GDI+ style; no browser; embedded resources and standalone EXE preferred |
| Path validation | Validate full destination paths before file operations against Windows, SMB and relevant external tool limits, including HandBrakeCLI. Flag reserved names and excessive lengths for manual correction. |
| Naming conflicts and shortening | Suggest shorter filenames that preserve essential identification information and always require approval before use. Review destination conflicts without automatic overwrites. Preserve automatic unique suffixes on Quarantine entry only. |
| Storage | Support SMB, NTFS, network storage, Windows shares and local drives. Respect path limits. |
| Encoding | HandBrake/HandBrakeCLI, H.264 Level 4.1. Use Profile-720p or Profile-1080p for MP4 and Profile-720p-Subs or Profile-1080p-Subs for MKV with subtitles. |
| Resolution | Downscale 4K to 1080p using Profile-1080p or Profile-1080p-Subs. Use Profile-720p or Profile-720p-Subs for SD with upscaling disabled. Use the Subs variant for MKV with subtitles. |
| Encoding bypass | Skip re-encoding compliant files that need no trimming or splitting. Remux without re-encoding for container-only changes. Both follow the same verification, staging, quarantine and cleanup rules as new encodes. |
| Metadata | TMDB and TheTVDB API keys; anime English name resolution using TVDB ID |
| API credentials | Use existing Windows user environment variables. Do not use Windows Credential Manager. |
| External services | Settings provides a connection test, current status and last successful connection time for TMDB, TheTVDB, Plex and OpenRouter. |
| API recovery | Retry failed requests up to three times with increasing delays, respecting provider limits and retry instructions. Keep unresolved lookups queued after retries. Suspend requests to a service with an authentication failure until credentials are corrected. Continue unrelated processing. |
| Environment variables | Use TMDB_API_KEY, TVDB_API_KEY, OPENROUTER_API_KEY, PLEX_URL (server address) and PLEX_TOKEN (access token). Show presence in Settings without revealing values. |
| API caching | Cache successful API responses to reduce repeated lookups and costs. Exclude credentials. |
| OpenRouter | Optional and disabled by default. Require model selection before first use. Consult only for failed or uncertain conventional identification. Limit input to filenames and relevant identification information, excluding paths and media contents. |
| OpenRouter budget | Default to $5 per month. Show monthly spending and remaining budget in Settings. Notify at 80%, stop at the configured limit and automatically resume unresolved requests when the monthly budget resets if OpenRouter remains enabled. |
| Scan scheduling | Schedule incremental scans daily, weekly or at custom intervals independently per Source and Plex directory. Postpone a scheduled scan while the same location is being scanned. Allow manual scans of a directory, drive or the entire collection. |
| File stability and monitoring | Require a configurable period without changes, defaulting to 10 minutes. Configure continuous monitoring independently per Source directory, disabled by default. |
| Missed scans | Automatically run one incremental scan per affected directory at startup, consolidating missed runs. All scheduled scans respect Dry Run and existing approval requirements. |
| Scan exclusions | Apply global and per-directory exclusions for subdirectories, filename patterns and extensions to scans and continuous monitoring. Retain existing inventory records and protect excluded files and directories from automatic cleanup. |
| Scan summaries | Report new, modified, missing, duplicate and unidentified files, elapsed time, files examined, errors and estimated recoverable storage. Support CSV export and direct navigation from a summary item to its review category. |
| Scan progress | Support pause and resume. Resume interrupted scans from saved progress after restart. Use incremental scans by default after the initial scan and offer a full rescan. |
| Processing priorities | Keep the application responsive. Prioritize inventory scans over independently pausable background visual duplicate analysis. Reuse valid results to minimize network traffic. |
| Progress reporting | Show elapsed and estimated remaining time, processing speed and completed and remaining file counts. |
| Performance settings | Support configurable CPU utilization limits. Hardware acceleration is optional and disabled by default. When enabled, use it where available and compatible with the selected HandBrake preset. |
| Concurrent processing | Allow simultaneous drive scans with configurable concurrency. Encoding can continue during scanning and review. Configure scanning and encoding resource limits independently. |
| Identification review | Automatically accept and reuse high-confidence matches. Explain uncertainty and show multiple candidates when available, each with poster, title, release year, synopsis and provider. Keep unsuccessful identifications in the Unidentified review category. |
| Identification overrides | Allow direct TMDB or TheTVDB ID entry. Protect manual confirmations and corrections until explicitly changed by the user. |
| File tracking | Carry confirmed identifications across recognized moves and renames. Review uncertain moves before transferring identification. Keep a searchable history of previous filenames and locations for active files. |
| Replacements and copies | Different content at the same path is a new file. A new copy with a certain content match automatically inherits the manually confirmed identification. |
| Missing files | Automatically remove missing-file records outside Quarantine after a successful scan confirms absence and possible moves are resolved. |
| Rejected matches | Allow users to view and reconsider previously rejected identification candidates. |
| Reanalysis | Reanalyze modified videos without overwriting manual identifications. Allow reidentification or reanalysis of individual files or groups. Remember manually rejected candidates to prevent repeated suggestions. |
| Identification cache | Store likely names and status in SQLite; do not repeatedly determine titles |
| Language | Retain only one normal English soundtrack when available, including for anime. Otherwise use non-English audio plus English subtitles. No-dialogue and silent-film exceptions apply. |
| Audio selection | Prefer normal English 5.1, then stereo, then other available English layouts including 7.1 and mono. Automatically choose the highest-quality equivalent track. Always exclude commentary and descriptive audio. |
| Audio fallback and review | Prefer the original production language over other dubs when normal English is unavailable, including for anime. Unidentified audio languages require manual review before encoding. |
| Audio encoding | The selected HandBrake preset governs all audio encoding settings. |
| English audio | Omit optional English dialogue subtitles for ordinary movies and TV. Enable forced English translations of foreign dialogue by default. |
| Subtitle sources | Prefer embedded subtitles. Accept matching external files only when required English subtitles are missing. Use SDH only as a fallback for unavailable standard dialogue subtitles. |
| Subtitle presentation | Include accepted external subtitles as selectable MKV tracks. Always keep subtitles selectable. Never burn them into the video. |
| Subtitle review | Suspend encoding and flag files for review when required English subtitles are missing from both embedded and external sources. Flag existing burned-in subtitles for manual review. |
| Anime | With English audio, default to Signs and Songs and retain optional English Full Dialog and Full Dialog Signs and Songs tracks as an exception. With non-English audio, default to English Full Dialog Signs and Songs when available. |
| Anime subtitle defaults | If English Signs and Songs is missing with English audio, leave subtitles off by default. With non-English audio, use English Full Dialog if Full Dialog Signs and Songs is missing. |
| External subtitles | Accept all supported formats that can be included as selectable MKV tracks without burn-in. Flag suspected synchronization issues for manual review. |
| Pre-encoding directories | Series name (starting year) Sxx Exx, wider episode count when required, four-digit year-based seasons; Looney Tunes (1929) S1938 E05 example |
| Season counts and padding | Use the full season count even for incomplete seasons. Temporarily use E00 when the total is unknown. For 100 or more episodes, use three-digit episode numbers throughout the season before and after encoding. |
| TV naming | Keep TheTVDB IDs exclusively in SQLite. Use three digits for seasons 100 through 999 and four for year-based seasons. |
| Media exceptions | Require manual review of uncertain splits regardless of filename format and of suspected mislabeled subtitles before encoding. Confirm silent-film and no-dialogue exceptions on first identification and remember confirmed language exceptions across scans. |
| Episode numbering | Default to TheTVDB aired order when filenames or other metadata providers disagree. |
| TV episode naming | Before encoding use S01E01-Episode Name.mkv. After encoding use Series Name (2020)/Season 01/S01e01-Episode Name.mp4 with the applicable extension. |
| Specials | Before encoding use TV Destination\Series Name (2020)\Season 00\S00E01-Special Name.mkv. After encoding use Encode Destination\TV\Series Name (2020)\Specials\S00e01-Special Name.mp4 with the applicable extension. |
| Movie naming | Stage Movie Name (2020).mkv directly in Movie Destination. Place a single theatrical output directly in Encode Destination\Movie. Keep TMDB identifiers exclusively in the database. |
| Multiple movie editions | Prefix alternative editions in Movie Destination before encoding. When staging both theatrical and alternative outputs, place the theatrical file in Movie Name (2020) and prefixed alternatives in Other. The original black-and-white release remains the theatrical version. |
| Edition exceptions | A lone alternative uses the primary output path Encode Destination\Movie\Movie Name (2020).mp4 with the applicable extension and no edition prefix. If a standalone theatrical release is already in Plex, notify the user for review without proposing or performing reorganization. Ask the user whether to apply edition naming to remastered, restored, international and television cuts. |
| Windows names | Replace colons with hyphens and remove other prohibited characters from names. |
| Embedded movie metadata | Record every alternative edition in the output file and SQLite. Read the edition note on subsequent scans. Existing descriptive metadata and comments may be cleared or reused by MediaOrganizer. TMDB IDs stay exclusively in SQLite. Dry Run never changes embedded metadata. |
| Movie title and year | Use only the English theatrical release name in Title. Preserve the release year in Year and the edition in its own note. Flag missing English theatrical titles for manual review. |
| TV metadata | Title contains only the English episode name. Flag missing English names for manual review. Year contains the episode's original air year. Store English series name, season number and episode number separately where supported. |
| Metadata precedence | Manual corrections override all providers. Prefer TMDB for movies and TheTVDB for television when providers disagree. |
| Combined output metadata | Retain only the video source filename without its path. Omit additional contributor filenames. |
| Embedded processing history | Include original source filename without its path, encoding date, HandBrake preset used, original video resolution and processing status (encoded, remuxed or passed through). |
| Plex year-based season | Looney Tunes (1929)/Season 1938/ containing five videos |
| Paths | Source Drives, Plex Drives, TV Destination, Movie Destination, Encode Destination, Quarantine Destination, Data Folder |
| Quarantine | In-app view, scan details and reason; remove quarantine file record when file removed |
| Dry Run settings | Enable on first launch and remember the last setting across sessions. Require confirmation of a filesystem change warning before disabling Dry Run. |
| Execution approval | Preserve Dry Run decisions but require fresh approval for actual execution. Revalidate all previously approved operations against the current filesystem before execution. |
| Dry Run | Persist SQLite updates and results while forbidding changes to media files/directories, including quarantine and encoding output; user may discard corrupt/outdated DB and rescan |

### Configuration and portability

MOP — Media Organizer for Plex (`MOP.exe`) targets 64-bit Windows 11 with Visual Studio, MSVC, C++17 and CMake. Allow one active instance per database. Updates are manual initially. Use HandBrakeCLI, FFmpeg and FFprobe. Evaluate libVLC for embedded previews and synchronized comparison. The playback engine choice remains subject to evaluation.

Use GPL version 3 only and develop features on branches. Reserve `main` for stable milestones.

Store startup configuration alongside the executable, falling back to `%APPDATA%\MediaOrganizer` if the executable directory is read-only. Default the configurable Data Folder to `%APPDATA%\MediaOrganizer`. The default backup location therefore resolves to `%APPDATA%\MediaOrganizer\Backups` unless the user changes either setting.

Embed application resources wherever practical. Keep external utilities such as HandBrakeCLI separately installed, detect them automatically on first launch and allow path configuration in Settings. Report missing dependencies while keeping unrelated functionality available. Normal operation requires no administrator privileges.

### Database backup and recovery

Check SQLite integrity at startup. If corruption is detected, offer backup restoration or a complete rebuild and require user approval before proceeding. Automatically back up changed databases daily and keep the seven most recent automatic backups. Support manual backup and restore. Allow separate export of title corrections and identification decisions for recovery after rebuilding.

Default automatic backups to `Data Folder\Backups` and allow a different directory in Settings. Keep manual backups until the user explicitly deletes them. After rebuilding, automatically offer to import previously exported corrections and identification decisions. Require manual review of conflicts.

Store settings separately from SQLite so they survive database rebuilds. Support manual settings export and import without API credentials.

### Network storage and transfer integrity

Support mapped drives and UNC paths, detect overlapping directories and avoid duplicate scans. Limit concurrent scans per NAS or computer. Retry offline drives every five minutes by default with a configurable interval. Provide configurable network bandwidth limits to protect Plex streaming.

Support both global and per-NAS bandwidth limits and allow different limits during specified hours.

Resume interrupted transfers when possible. Require full-file SHA-256 verification for every network transfer and every transfer between different local physical drives before declaring success or removing a move's source. Verify interrupted transfers within one physical drive with a full-file checksum or equivalent check. Restart from the beginning on checksum mismatch. All transfer failures share a limit of three automatic retries per transfer before manual intervention.

Default to a 10 GB free-space reserve per destination, configurable individually. If storage is insufficient, warn the user and suspend only the affected operation. Continue unrelated work. Resume automatically once the operation can complete while preserving the reserve.

### Approval policy

Move approved source files into staging with transfer verification. If an approved file changes before execution, invalidate the affected approval and return it for review. Automatically remove non-resumable partial transfers and incomplete encodes only in live mode when the originals are intact and MOP ownership of the temporary file is confirmed.

- Require individual approval for directory renames, existing Plex file replacements, combining media sources and uncertain media identifications.
- Permit batch approval for standard file renames, quarantine of confirmed or high-confidence duplicates or unplayable media, encoding jobs and quarantine restoration. Probable and possible duplicates require individual review.
- Permit batch permanent deletion with explicit confirmation. Preserve the previously approved automatic cleanup exceptions and all Dry Run protections.

### Quarantine organization and history

Include the original source drive identifier in the directory structure. Preserve this identity through staging so it remains available during recovery.

Separate Movie and TV, then group by reason, including Duplicates, Unplayable, Existing in Plex and Encoded Originals. Preserve TV series and season folders under each reason. Automatically suffix colliding filenames on entry and preserve original filenames in SQLite. After confirmed removal, delete the quarantine file record and keep the date, filename, action and reason in a separate activity log.

Use the primary reason for directory placement and store all applicable reasons in SQLite. Use Quarantine Destination\Unidentified for unknown media types. A successful scan confirming absence from the accessible containing directory establishes external removal. Files quarantined because they already exist in Plex follow the same indefinite retention and explicit deletion approval rules as duplicates.

### Activity logging

Log all completed file operations and record failures with their reasons and error messages. Keep Dry Run records separate from actual operations. Support CSV export. Automatically purge entries more than 30 days old and retain the manual cleanup option for eligible entries. This threshold does not affect media retention.

### Quarantine review

Keep duplicates and unplayable media indefinitely until restored or explicitly approved for deletion. Filter by reason, date, original location, movie, series and season. Allow individual and batch restoration to original locations or permanent deletion. Require deletion confirmation showing file count and total space expected to be recovered. The separate automatic cleanup rule for verified processing originals remains unchanged.

### Quarantine restoration

Default to the original location and allow a user-selected alternative. Pause a conflicting file for the user's decision. Automatically recreate a missing original directory on an accessible drive or share. Defer restoration to unavailable destinations until access returns. Continue restoring unaffected files in the batch.

### Source directory cleanup

Wait for the associated download to finish and files to stabilize before automatic source cleanup, including permanent deletion of .NZB, .PAR and .PAR2 files in normal operation. Permanently delete .NFO, .SFV, .DIZ and confirmed sample videos only after user approval.

Delete external subtitles once their inclusion in a verified MKV is confirmed. Delete accompanying artwork after successful media verification. Automatically remove empty source subdirectories after successful processing. Always preserve configured Source Drive roots. Dry Run only previews cleanup.

Flag unused external subtitles and other accompanying files without a specific cleanup rule for manual review before deletion.

### Identification confidence

Initial thresholds are adjustable in Settings and subject to testing. Automatically accept at 95% or above, recommend a match for review from 80% to below 95%, show candidate matches from 50% to below 80%, and classify below 50% as Unidentified. Conflicting evidence always requires manual review. Explain the supporting evidence and show User Verified instead of a percentage for manual confirmations. Use separate, more conservative visual duplicate thresholds. File operation approvals remain unchanged.

### Visual duplicate confidence

Initial thresholds are independently adjustable in Settings. High-confidence duplicates (99% and above) qualify for batch quarantine approval. Probable duplicates (95% to below 99%) and possible duplicates (85% to below 95%) require individual review. Below 85% is insufficient visual evidence. Matching full-file SHA-256 checksums establish exact duplicates. Neither scores nor checksums authorize automatic deletion.

Highlight differences in runtime, opening and closing credits and scene order. Suppress repeat recommendations for pairs confirmed as distinct until either file changes.

### Media integrity

Check playability during initial analysis, detect missing video or audio streams and unexpectedly short durations, and flag suspected incomplete downloads for review. Show supporting details for detected corruption. Offer thorough scans of selected files and directories on demand.

Skip active downloads and files being modified until stable. Automatically recheck suspected incomplete downloads before classifying them as unplayable. Compare unusually short videos against available runtime metadata, accounting for shorts and cartoons. Reuse cached integrity results for unchanged files while allowing on-demand rescans.

For corrupted Plex files, notify the user, leave the file untouched and automatically search the source inventory for replacements. Individual approval remains mandatory for replacement.

Use one Unplayable category for partial corruption and complete playback failure. The absence of a better copy creates no retention exception. Existing quarantine and deletion approvals remain in force.

### Quality and editions

Genuine 1080p can qualify as an upgrade over 720p. Flag suspected artificial upscales for review. Consider compression artifacts, sharpness, noise and picture detail. Better audio alone can justify an upgrade recommendation. Every Plex replacement requires explicit user approval.

Theatrical releases, director's cuts, extended editions, unrated versions and colorized versions are distinct content eligible for separate retention.

### Combining media sources

Each combination requires explicit approval. Video from one copy may be combined with audio or subtitles from another copy of the same edition. Verify audio and subtitle synchronization before accepting the result. Preserve both originals until the output passes verification and is confirmed on disk and in Plex. Replacing an existing Plex file still requires explicit approval.

Within an approved combination, automatically correct a constant audio offset when confident. Suspend combinations with progressive drift for manual review. Reject combinations with missing or extra scenes and flag them for review. If combining fails, offer the best individual source as an alternative.

### Encoding queue

Default to one simultaneous encode with a configurable maximum. Pausing the queue lets active jobs finish. An individual active encode can also be paused immediately. Users can reorder, prioritize and remove pending jobs. Pending jobs survive restarts. Resume interrupted encodes when possible and otherwise restart them from the beginning. Flag failures for review and continue the remaining eligible jobs.

### Restart and unattended operation

Start with Windows is optional and disabled by default. On application restart, automatically resume a previously running encoding queue and keep a paused queue paused. Prevent Windows sleep during active encoding, scans and file operations.

Make minimizing to the Windows system tray configurable in Settings. Provide tray access to processing status, pause, resume and exit. When closing during processing, offer minimize, pause or exit. Provide optional queue completion and error notifications.

Automatic shutdown is disabled by default. When enabled, wait for all encoding jobs to succeed and active scans and file operations to finish. Show a 60-second countdown with a Cancel option. Each automatic shutdown requires explicit re-enabling for the next use.

### Encoding and source retention

MediaOrganizer manages the queue and starts HandBrakeCLI automatically after approval. Verify playability, expected duration, resolution, audio and subtitle tracks, and encoding errors. Hold Plex-named outputs in Encode Destination. Automatic delivery to Plex was declined pending the final library layout and backup policy. Existing Plex replacements require explicit approval.

Use separate TV and Movie subdirectories under Encode Destination with final Plex folder and filename conventions. Move originals from TV Destination or Movie Destination to the corresponding Quarantine Destination subdirectory only after MediaOrganizer verifies the outputs. Flag failures for review and preserve the original, returning it to its staging location if it has already moved.

After Plex transfer, automatically remove the quarantined original only once each specific replacement is verified on disk and in Plex. If the evidence could refer to the prior copy, retain the original and require manual review. The user deferred discussion of backup procedures.

### Multi-episode TV files

The user confirmed that two episodes sharing an intro and outro are encoded separately between successive episode-boundary fades to black. Omit the shared intro and outro. Each output takes its own episode number and corresponding title. Both `S01e01e02` and `S01e01-e02` occur, and the title separator can vary.

The user extended this rule to three or more episodes. Proceed automatically with confident splits and flag uncertain ones for review. Use TheTVDB when titles cannot be reliably extracted from the filename. Retain 0.5 seconds of black at each end of every episode where available, using the darkest frame of the fade when the black interval is too short.

Skip episodes with satisfactory verified Plex copies. When new outputs are produced, quarantine the original under Encoded Originals after every episode is verified. If all episodes are skipped because they already have satisfactory verified Plex copies, offer quarantine under Existing in Plex and require explicit approval for deletion.

### Plex reconciliation

The user selected both sources for reconciliation and skipped-episode verification. Compare MediaOrganizer's SQLite inventory from Plex Drives scans with Plex Media Server library records obtained through the Plex API.

Conflicts require manual review before an episode counts as verified. MediaOrganizer may request a Plex library refresh for files Plex has not recognized. During a Plex outage, continue scanning, identifying and comparing available media and defer operations that require Plex verification.

The user confirmed grouped automatic Plex library refreshes during normal operation for files Plex has not recognized. During Dry Run, only the user may initiate a refresh.

### Single-episode TV files

Remove intros and outros when encoding single-episode TV files. Preserve cold openings and story scenes during or after the closing credits. Proceed automatically when confident and flag uncertain cuts for review.

### Testing and production access

Initial testing uses only synthetic media and isolated test directories. Simulate network failures, insufficient storage, interrupted transfers and database corruption. Verify zero media filesystem changes during Dry Run. Test known duplicates, alternate editions and visually similar distinct content, prioritizing avoidance of false duplicate classifications. Measure LAN throughput before setting minimum speeds.

Production media access requires successful testing followed by explicit user authorization. All destructive-operation safeguards must pass testing before production filesystem changes.

On the representative test collection, high-confidence duplicate classifications must have zero false positives. At least 99% of automatically accepted title identifications must be correct. Document and resolve every failed acceptance test before production deployment and provide a formal test results report for user review.

### Requirements review

The comprehensive requirements review covered sections 1–14, the decision log and the project guidance. The user resolved the three cleanup questions.

### Detailed design authorization

Detailed design is authorized. Application coding requires separate approval. Prefer a dedicated workspace for isolated testing. Offer Light and Dark themes with Light as the default. Ask before replacing letters with diacritics by equivalent unmarked letters.

### Public repository and download workflow

MOP (Media Organizer for Plex) tracks the README, ignore rules, agent guidance and reviewed design documents together. Keep personal configuration and unredacted snapshots outside public version control.

Always exclude the temporary work subtree from scanning, monitoring and cleanup. Run normal media integrity checks on stable files in the download root even after failed PAR verification. A file that fails PAR verification but passes media integrity checks may proceed with user approval. Downloads moved to other configured Source directories count as complete after the stability interval.

For downloads remaining in the root, require both the configured period without changes (10 minutes by default) and confirmed absence of associated temporary files. A read-only presence check is allowed despite the temporary subtree's exclusion from media scans. In live mode, automatic .NZB, .PAR and .PAR2 deletion then applies even if PAR verification failed.

## Accepted or working assumptions

- Reconsider cached automatic identifications when the underlying media changes materially or the user requests reconsideration. Manual confirmations remain protected.
- Source and Plex paths are editable lists of directories, not single drive letters.
- Keep a persistent visual indicator of the current Dry Run setting.
- Validate LLM suggestions against metadata. LLM output has no direct authority to change media. Credentials should not be committed or exposed.
- Prefer quarantine and verification over immediate destructive actions; never use uncertain matches as grounds for automatic deletion.
- Earlier assistant sketches, example batch sizes, stack suggestions (Python/web/PostgreSQL/Tdarr), illustrative scores and directory/filename examples are not final requirements. C++17/native Windows/SQLite/HandBrake supersede earlier stack ideas.
- Some guidance, such as preserving original paths and distinguishing content records from file records and planned from executed actions, is a requirements-level working principle, not an approved schema.

## Transfer decision

Keep AGENTS.md at the repository root and project documents under docs. The latest authorization below governs implementation.

## Phase 1 authorization

The user approved WORK_FLOWS.md and all seven screen mockups. Phase 1 covers the native application foundation, main window, Light and Dark themes, and settings. Use a feature branch and isolated tests. Phase 2 requires explicit user approval. No production access is authorized.

### Phase 1 corrective review

The user approved correcting the three pre-merge findings and six interface and recovery improvements on the Phase 1 branch. Resolve directory aliases and keep the session lock stable when the data folder appears. Show Source, Plex and temporary work together with safety checks. Preserve readable text and themed prompts, distinguish tool availability from path configuration, provide settings recovery and embed a dedicated application icon. Phase 2 and merging remain on hold.

### Final Phase 1 mode review

The user approved keeping the mode indicator and switch visible while the workspace scrolls. Entering Dry Run must remain possible during a location conflict. Allow editing the conflicting paths directly. Continue to block Live mode and ordinary saves of conflicting paths. The implementation also starts in Dry Run on a newly detected startup conflict and warns if protection cannot be persisted.

## Phase 2 authorization

The user approved Phase 1 and its merge into main. Phase 2 is limited to SQLite storage, integrity checks, backups, recovery and activity logging. Scanning remains deferred. Phase 3 requires explicit user approval. No production access is authorized.

During Phase 2 a confirmed rebuild starts an empty database, preserves the old file and offers to import saved decisions. Repopulating the inventory by scanning remains deferred.

### Phase 2 review

The user approved all five corrections. Validate the complete versioned database structure before accepting a database or backup. Preserve orphaned SQLite companion files and block initialization pending review. Enforce one instance per database, including aliases. Record operation-specific failures and settings exports without sensitive details. Present long decision conflicts in full for manual review. Merging and Phase 3 remain on hold.

### Phase 2 scanning extension

The user authorized starting the deferred scan work separately from publishing the Phase 2 corrections. Begin with read-only discovery using synthetic locations. This does not authorize production access, merging into main or Phase 3.

The user authorized desktop integration, persistent inventory updates, scheduling and resume on the existing scan branch. Phase 3 and merging remain on hold. The implementation uses minutes per Source or Plex folder, resumes interrupted work automatically and preserves deliberate pauses until the user resumes.

### Scan review corrections

The user approved all eight scan review recommendations. Pin the location before saving observations, detect replacements, preserve identity through confirmed moves, restart the stability interval on observed changes and protect deliberately skipped links without retry loops. Account for resumed progress, enforce CPU and network budgets and retain selectable scan history with missing candidates and errors. Remain on the scan branch. Merging, Phase 3 and production access remain unauthorized.

### Final Phase 2 scan review

The user approved preserving the original inventory ID when the destination is scanned first or another file takes the original path. Preserve independently reviewed records and hold ambiguous matches for review. Show readable dates in History and Paths, match accented letters across case differences, and display new, modified and missing counts for each folder in the summary. Merging and Phase 3 remain on hold.

## Phase 3 authorization

The user approved Phase 2 and its merge into main. Phase 3 is authorized on a new branch from main. Phase 4 requires separate explicit approval. Production access remains on hold.

The user approved movie and TV episode identification, TMDB and TheTVDB integration, persistent caching, confidence scoring, manual review and preservation of user corrections on `feature/phase-3`. Defer duplicate comparison to a later phase.

### Phase 3 pre-merge corrections

The user approved corrections 1–7. Invalidate outdated episode evidence, retain the exact failed request, recover verified decisions after file edits, withdraw unavailable matches, keep filters and counts consistent, preserve rejection history across searches and allow selected-file refresh.

Issue 8 is deferred to the future duplicate comparison phase. At that time, consider a confirmed identification for reuse on a separate copy only when the content match is certain. Preserve separate physical records. This decision does not authorize duplicate comparison, Phase 4 or a merge.

## Phase 4 authorization

The user approved Phase 3 and its merge into main, authorized Phase 4 on a new feature branch from main and reserved Phase 5 for separate approval. Production access remains on hold.

The working scope on `feature/phase-4` is read-only exact and visual duplicate detection, verified identification reuse for certain copies, comparison history and keeper preferences. This is an implementation assumption based on the approved comparison workflow. Synchronized playback, upgrade recommendations and changes to media remain deferred.

### Phase 4 pre-merge corrections

The user approved correcting all eight findings on the existing feature branch. Require independent timeline evidence for the highest visual band, suspend conflicting inherited labels, preserve revision-bound pair decisions through rebuilds, resume fresh work, retain evidence outside the analysis scope, resolve competing preferences, reject stale review submissions and allow review during analysis. Repeat synthetic validation before merge review. Merging and Phase 5 remain on hold.

## Phase 5 authorization

The user approved Phase 4 and its merge into main. Phase 5 is authorized on a new feature branch from main. Include automated quality and upgrade recommendations alongside playback and review tools. Phase 6 requires separate explicit authorization. Production access remains on hold.

The playback implementation uses the configured FFmpeg and FFprobe tools following the local libVLC evaluation. External playback uses the saved player or the Windows file association. Quality guidance is advisory. A keeper preference never authorizes combining tracks, replacing a Plex file or disposing of another copy.

## Phase 6 authorization

The user approved Phase 5 and its merge into main. Phase 6 is authorized on `feature/phase-6` from main. Phase 7 requires separate explicit authorization. Production access remains on hold.

The user approved movie and TV reconciliation, Plex coverage verification, grouped review and Dry Run staging plans for Phase 6. Defer live file transfers and encoding. Saving a plan cannot approve a replacement, quarantine, deletion or future execution.

### Phase 6 pre-merge corrections

The user approved addressing all seven review findings. Keep settings writes and active storage outside media folders. Track both sides of conflicting Plex records, preserve edition labels and revalidate stored plans and drafts. Apply the service failure policy to Plex reads and support cancellation throughout coverage checks. Repeat regression testing, the independent Dry Run safety audit and the pre-merge review using isolated synthetic data. Merge and Phase 7 remain on hold.

## Phase 7 authorization

The user approved Phase 6 and its merge into main. Phase 7 is authorized on `feature/phase-7` from main. Use isolated synthetic fixtures only. Production access and Phase 8 require separate explicit authorization.

Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Encoding and quarantine remain deferred. Approval applies only to the reviewed staging move. Existing Plex files must remain untouched.

### Phase 7 pre-merge corrections

The user approved the seven review corrections. Revoke pending approvals when entering Dry Run during background work. Check download completion and media integrity before staging. Bind the approval to the destination directory. Support fresh review of already published moves. Restart safely after a missing partial and wait for temporary locks without charging a retry. Save Live mode selections separately from simulations and execution approvals. Recheck these behaviors on synthetic fixtures before merging.

## Phase 8 authorization

The user approved Phase 7 and its merge into main. Phase 8 starts on `feature/phase-8`. The user authorized read-only inspection of media to select and copy a representative collection of 100–200 files into an isolated workspace. Verify each copy with SHA-256. Keep identifying evidence and expected results in the private workspace.

Begin with offline Dry Run validation on those copies. The authorization does not cover changes to originals, production application scans, Plex connections, external provider calls or paid services. Phase 9 remains on hold.

### Phase 8 frame-rate comparison

The user approved correcting missed visual comparisons between copies played at different frame rates. A matching estimated frame count alone cannot establish duplicate content. Require visual agreement throughout the program, present speed-adjusted results for individual review and keep the existing safeguards for preferred copies and file operations.

### Phase 8 review feedback

Use folder evidence to distinguish TV extras from movies. A season pack's episode count does not identify an individual episode. Preserve four-digit year seasons. Look for official specials under Season 00 and ask for an aired number when a disc number is uncertain. Keep edition words in episode names. Compare ambiguous multi-episode boundaries with the official listing and obtain individual review before splitting uncertain cases.

Show the video stream bitrate separately from the total file bitrate, alongside audio languages and subtitle labels. Around 1,900 kb/s for 720p is a useful review clue, never proof of vetting or a reason to replace a copy. Prefer a verified 1080p upgrade where available with equivalent content and suitable tracks. Keep uncertain pairs open.

For future encoding work, use BHP-720p for cartoon shorts. A title card near 15 seconds may help identify a short. A matching external English subtitle filename can be a lead, but an English suffix alone does not establish forced coverage or synchronization. A confirmed silent work may have unlabelled audio. Keep individual exceptions and all review data private.

## Phase 9 authorization

The user approved Phase 8 and its merge into main. Begin Phase 9 on `feature/phase-9` from main. Phase 10 requires separate explicit authorization.

The user approved encoding plans and preset selection, audio and subtitle selection, output naming and preflight validation, and a persistent Dry Run queue. Test with isolated synthetic fixtures. Live encoding and quarantine remain deferred. The Phase 8 permission for media copies does not authorize additional access.

### Phase 9 pre-merge corrections

The user approved all seven review recommendations. Preserve escaped track titles and exclude commentary and descriptive audio. Treat negative or contradictory subtitle labels and unknown language codes as review items. For English anime audio, keep forced translations selectable when Signs and Songs is absent and leave subtitles off by default. Require container evidence before planning pass-through. Invalidate stale previews after configuration changes. Reuse confirmed silent or no-dialogue exceptions for the same identified movie edition or episode across rescans.

## Phase 10 authorization

The user approved Phase 9 and its merge into main. Begin Phase 10 on `feature/phase-10` from main. Phase 11 requires separate explicit authorization.

The user selected Dry Run validation of HandBrake presets, stream compatibility, subtitle timing, cut points and free space. Defer live encoding and quarantine. The queue cannot grant live approvals. Use synthetic inputs for testing.

The user approved all six Phase 10 review recommendations. Recognize current and legacy HandBrake container names, verify foreign-audio search and burn controls, check audio timing and conversion settings, withhold cuts across suspicious frame gaps, separate source subtitle timing from episode coverage and report incomplete capacity estimates across the affected volume.

## Phase 11 authorization

The user approved Phase 10 and its merge into main. Begin Phase 11 on `feature/phase-11` from main. Phase 12 requires separate explicit authorization.

The user approved encoding, remuxing, pass-through and output verification using isolated synthetic media. Keep live processing and quarantine deferred. Use generated presets and media only. The desktop Dry Run queue retains its existing restrictions.

The user approved all six pre-merge corrections. Check video duration and continuity from decoded frames, verify both episodes by picture and sound, require actual subtitle disposition flags, test standalone and grouped editions, protect every fixture directory and allow multiple jobs to use the same preset name.

## Phase 12 authorization

The user approved Phase 11 and its merge into main. Begin Phase 12 on `feature/phase-12` from main. Phase 13 requires separate explicit authorization.

The user selected multiple audio tracks, external subtitles, anime defaults and variable frame rates for Phase 12. Keep all processing confined to generated test media. Live processing, quarantine and delivery to Plex remain deferred.

The user approved the four Phase 12 review corrections. Bind subtitle text to its ordered cue interval, preserve embedded tracks when adding external dialogue, verify the actual hearing-impaired disposition, and reject unexpected synthetic sidecar timing before encoding. Keep independent final checks.

## Phase 12 approval and roadmap

The user approved Phase 12 and its merge into `main`. The [roadmap](ROADMAP.md) records completed milestones and proposes a sequence for remaining work. Phase 13 remained pending at the time of that decision.

## Phase 13 authorization

The user authorized Phase 13 on a new branch from main under the roadmap, requirements and detailed design. Expand isolated tests using generated inputs, simulated individual combination approvals and generated presets. Keep desktop processing, production media, live services, quarantine and Plex delivery out of scope. Phase 14 requires explicit user authorization.

### Phase 13 corrective review

The user approved correcting five findings on the Phase 13 branch. Test spatial and colour differences, silent stereo encodes, misplaced subtitle text, single-episode story material and unconfirmed forced subtitles. Exercise short fades through actual isolated encoding. Repeat synthetic tests, Dry Run and isolation checks and review before merging. Phase 14 remained on hold during that review.

## Phase 14 authorization

The user approved Phase 13 and its merge into main, then authorized Phase 14 under the roadmap, requirements and detailed design. Use an isolated desktop queue with disposable media and simulated services. Phase 15 requires separate authorization.

The implementation uses a second build of the Windows shell with generated movie inputs and no library, network or production settings workflow. Approval applies only to a generated job. Shutdown is simulated. These sandbox choices do not change the requirements for production processing.

### Phase 14 corrective review

The user approved six corrections before merge. Preserve individual pauses independently across restart, supervise probes alongside the other tools, distinguish verification failures from storage waits, revoke execution even if the Dry Run checkpoint fails, recheck the combined reservation during concurrent work and preserve every error in each notification batch. Repeat synthetic tests and both safety audits. Phase 15 remains on hold.

## Phase 15 authorization

The user approved the Phase 14 merge and authorized Phase 15 on a new branch from main. Use the roadmap's disposable-file scope for quarantine and restoration. Phase 16 requires separate explicit authorization. No live media, real shares, Plex delivery or permanent cleanup is authorized.

### Phase 15 corrective review

The user approved six corrections on the existing branch. Validate the complete episode set, recover interrupted groups together, defer when output checks are unavailable, bind verification to the specific contributors and replacement, reconcile restored input evidence across restarts and allow a choice after a restore conflict. Repeat synthetic tests, both safety audits and the pre-merge review. Keep Phase 16 on hold.

## Phase 16 authorization

The user approved the Phase 15 merge and authorized Phase 16 on a new branch from main. Simulate external placement and Plex evidence. Exercise cleanup only on disposable generated fixtures. Access to real downloads, media, shares and Plex remains outside this scope. Phase 17 requires separate explicit authorization.

### Phase 16 corrective review

The user approved six corrections on the Phase 16 branch. Reject older observations, protect downloads with associated temporary work, verify the specific artwork, reconcile interrupted removals, distinguish unrelated titles and discard obsolete refresh requests. Add regressions, repeat synthetic testing and both safety audits, then review again before merging. Phase 17 remains on hold.

The clean Release suite passed all 23 tests. Dry Run comparisons preserved media listings and fingerprints. A production-only build excluded the cleanup target, both desktop executables passed the isolation checks and the sandbox rejected external input. The [open questions](OPEN_QUESTIONS.md#validation-before-adoption-or-distribution) record an earlier window timeout and repeat results.

## Phase 17 authorization

The user approved and merged Phase 16 and authorized Phase 17 on a new branch from main. Proceed with local synthetic checks only. Defer SMB, Plex server access and LAN measurements. Local simulated responses and generated data do not establish interoperability, permission to use real media or a minimum network speed. Phase 18 needs separate explicit authorization.

### Phase 17 corrective review

The user approved four corrections on the same branch. Apply revised spending caps and initialize the first balance, verify successive notifications against exact inventory changes and exercise the real service diagnostics through display, activity storage and export. Repeat local synthetic tests, both safety audits and pre-merge review. Keep Phase 18 on hold.
