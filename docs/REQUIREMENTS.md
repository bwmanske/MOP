# MediaOrganizer — Requirements

Status: Phases 1–16 are approved and merged. Phase 17 covers local synthetic workflow checks. SMB, test Plex access and LAN measurements are deferred. Phase 18 requires separate explicit approval.

Phase 3 covers movie and TV episode identification, TMDB and TheTVDB integration, persistent caching, confidence scoring, manual review and preservation of corrections. Phase 4 covers read-only duplicate comparison. Phase 5 includes playback and review tools plus automated quality and upgrade recommendations. Phase 6 covers movie and TV reconciliation, Plex coverage verification, grouped review and Dry Run staging plans. Phase 7 covers explicitly approved staging moves, transfer verification, recovery, retry and free-space handling, and Dry Run safeguards. Encoding and quarantine remain deferred.
Baseline: 2026-12-20. See DECISIONS.md for accepted assumptions and OPEN_QUESTIONS.md for unresolved details.

## 1. Purpose and scope

Manage large Windows-based Plex collections of movies, TV episodes and season packs. Automate identification, naming, comparison, organization and encoding preparation while keeping consequential actions under human control.

- Existing Plex media is vetted and is the trusted starting point, not necessarily the highest-quality version.
- Identify duplicate *visual content*, even when filenames, resolutions, bitrate, codecs and containers differ. Be conservative: sending genuine duplicates to review is preferable to incorrectly marking different content as duplicate.
- Recognize prefix/suffix release text and inconsistent names.
- Support independent, manageable review batches; do not require reviewing thousands of changes before submitting any work.
- Most actions require human review before execution; directory renames specifically require manual verification.
- Apply the source directory cleanup rules in section 13. Do not assume permission to delete unrelated sidecar files.
- Distinguish new media, existing media, duplicates, possible upgrades, missing episodes/seasons, unplayable media and uncertain matches.

## 2. Platform and packaging

- Prefer a dedicated volume for project work and isolated testing when available. Preserve the configured Data Folder and media paths.

- Use the display name **MOP — Media Organizer for Plex** and executable name `MOP.exe`. The minimum platform is 64-bit Windows 11.
- Use Visual Studio with MSVC, C++17, CMake and GDI+ or comparable native Windows GUI technology.
- Allow only one active application instance per database. Initially, users install updates manually.
- Use HandBrakeCLI, FFmpeg and FFprobe as external utilities. Evaluate libVLC for embedded previews and synchronized comparison before adopting it.
- License MOP under GPL-3.0-only. Develop changes on feature branches and reserve `main` for stable milestones.
- No browser-based interface, even if native presentation is less polished.
- Prefer one portable executable without an installer. Embed all application resources wherever practical.
- Store startup configuration alongside the executable. If that directory is read-only, use `%APPDATA%\MediaOrganizer` for startup configuration. Normal operation must not require administrator privileges.
- Keep external utilities such as HandBrakeCLI separately installed. Automatically detect installed utilities on first launch and allow the user to configure their paths in Settings.
- Report missing dependencies and keep unrelated functionality available.
- SQLite for persistent inventory, title identification, review and processing information.
- Support local drives, NAS devices and other Windows computers over SMB, using NTFS where applicable.
- Support both mapped drive letters and UNC network paths. Detect overlapping configured directories, including mapped and UNC paths to the same location, to avoid duplicate scanning.
- Before every file operation, validate the complete destination path against the applicable Windows, SMB server and external tool limits, including HandBrakeCLI when used. Check individual names and the full path, including any added suffix.
- Detect and flag reserved Windows names and paths exceeding supported lengths for manual correction. Suggest shorter filenames that preserve essential identification information. Require user approval before applying any shortened filename. Never silently truncate names.
- Present destination filename conflicts for review. Never automatically overwrite an existing file. The approved unique-suffix rule applies only on entry into Quarantine (section 11). Restoration conflicts require review.

## 3. Settings

| Setting | Meaning |
|---|---|
| Theme | Light by default. Allow the user to switch between Light and Dark. |
| Source Drives | Multiple directory paths containing raw media to scan |
| Identification confidence | Adjust the thresholds for automatic acceptance, recommended matches, candidate review and Unidentified status. |
| Visual duplicate confidence | Adjust duplicate thresholds independently of title identification thresholds. |
| File stability interval | Require at least 10 minutes without changes by default. Allow the user to adjust the interval. |
| Scan schedules | Configure daily, weekly or custom incremental scan intervals independently for each Source and Plex directory. |
| Continuous directory monitoring | Enable detection of new files between scans independently for each Source directory. Disabled by default. |
| Scan exclusions | Configure exclusions for subdirectories, filename patterns and file extensions both globally and per directory. |
| Drive retry interval | Retry unavailable drives every five minutes by default. Allow the user to change the interval. |
| Minimum free space | Reserve 10 GB by default at each destination. Allow a different reserve for each destination. |
| Network bandwidth | Configure global and per-NAS bandwidth limits, with different limits during user-specified hours. |
| CPU utilization | Allow the user to set CPU utilization limits for processing. |
| Hardware acceleration | Disabled by default. When enabled, use acceleration where available and compatible with the selected HandBrake preset. |
| Plex Drives | Multiple directory paths containing vetted Plex media |
| TV Destination | Directory containing vetted TV seasons ready for encoding |
| Movie Destination | Directory containing vetted movies ready for encoding |
| Encode Destination | Holding directory with separate TV and Movie subdirectories using final Plex folder and filename conventions |
| Quarantine Destination | Quarantine root with separate TV and Movie directories, each organized by reason |
| Data Folder | Location for the SQLite database and application data. Defaults to `%APPDATA%\MediaOrganizer`. |
| Automatic backup directory | Defaults to `Data Folder\Backups`. The user can select a different directory in Settings. |
| Dry Run | Checkbox protecting media files and directories from modification while allowing persistent database updates |
| External media player | Use the Windows default player unless the user selects another player in Settings. |
| Start with Windows | Launch MediaOrganizer when Windows starts. Disabled by default. |
| Minimize to system tray | Choose whether minimizing MediaOrganizer during processing sends it to the Windows system tray |
| Encoding notifications | Optional notifications when the queue finishes or an encoding error occurs |
| Automatic shutdown | One-time shutdown after successful encoding and completion of active scans and file operations. Disabled by default. |

Source Drives and Plex Drives should allow adding, editing and removing multiple paths. Support HandBrakeCLI tool and preset configuration.

### External services

- Read API credentials from the existing Windows user environment variables. Do not copy credentials into Windows Credential Manager, settings, SQLite, logs or exports.
- Use `TMDB_API_KEY` for TMDB, `TVDB_API_KEY` for TheTVDB and `OPENROUTER_API_KEY` for OpenRouter. Read the Plex server address from `PLEX_URL` and its token from `PLEX_TOKEN`. In Settings, show whether each required variable is present without displaying its value. Presence alone does not establish a successful connection.
- For TMDB, TheTVDB, Plex Media Server and OpenRouter, show each service's connection status and most recent successful connection time in Settings. Provide a Test Connection option for each service.
- OpenRouter assistance is optional and disabled by default. Require the user to select a model in Settings before first use.
- Default the configurable OpenRouter spending limit to $5 per month. Show current monthly spending and remaining budget in Settings. Notify the user when spending reaches 80% of the configured limit and stop requests at the limit.
- When the monthly budget resets, automatically resume budget-paused identification requests if OpenRouter is enabled and the titles remain unresolved. Skip titles already resolved through manual review or other lookups.
- Cache successful API lookup responses to reduce repeat requests and costs. Exclude credentials from cached data.
- Automatically retry failed API requests up to three times after the initial attempt, increasing the delay between retries. Respect provider rate limits, provider retry instructions and the OpenRouter spending limit.
- After retries are exhausted, keep unresolved lookups queued for later processing. Continue unrelated work.
- On authentication failure, suspend requests and retries to the affected service until its credentials are corrected. Other services remain available.

Store application settings separately from SQLite so they survive a database rebuild. Support manual settings export and import. Exclude API credentials from both operations.

## 4. Dry Run (latest confirmed behavior)

Dry Run is for testing without changing the media filesystem, not for discarding results.

Allowed:
- Read-only media scans and analysis; duplicate detection, comparison and metadata lookup.
- Reading and writing SQLite, saving scan results, titles, confidence, review decisions and planned operations.
- Displaying proposed filesystem and encoding actions.
- Requesting a Plex library refresh only when the user manually initiates it. Automatic refresh requests are disabled during Dry Run.

Prohibited:
- Creating, renaming, moving, copying, modifying or deleting media files/directories.
- Writing, changing or clearing embedded metadata or comments. Dry Run may read embedded information and store the results in SQLite.
- Moving anything into or out of Quarantine; running encodes that write output.
- Recording simulated operations as actually completed.

Persistent SQLite updates, including database files needed for normal operation in Data Folder, are explicitly allowed. A corrupt or outdated database may be discarded and rebuilt by rescanning (user elects when to do so; do not automatically discard it).

- Enable Dry Run on first launch. On later launches, restore the previous setting when the configured paths are safe. Keep the mode banner and switch visible during horizontal and vertical scrolling. Allow switching to Dry Run and correcting folders even if saved locations now overlap.
- Before disabling Dry Run, warn that actual filesystem changes will be permitted and require confirmation.
- Preserve review decisions and planned operations. Every operation approved during Dry Run requires fresh approval before actual execution. Confirming the mode change does not approve any operation.

## 5. Scanning, identification and persistent data

### Database backup and recovery

- Check SQLite database integrity at application startup. If corruption is detected, offer to restore from an available backup or rebuild the database by rescanning. Require explicit user approval before either action. Never automatically discard or reset the database.
- Automatically back up the database daily when changes have been made. Retain the seven most recent successful automatic backups.
- Allow the user to create and restore database backups manually. Retain manual backups indefinitely until the user explicitly deletes them. The seven-backup limit applies only to automatic backups.
- Allow independent export of manually corrected titles and user identification decisions so they can be recovered after a database rebuild.
- After a database rebuild, automatically offer to import previously exported corrections and identification decisions. Import only if the user accepts. Require manual review of conflicting corrections before applying them.

### Scan progress and resource limits

- Keep the application responsive during all background processing.
- Prioritize basic inventory scanning over resource-intensive visual analysis. Run visual duplicate analysis as a separate background operation that can be paused and resumed independently.
- Display elapsed time, estimated remaining time, processing speed and counts of completed and remaining files.
- Reuse valid analysis results whenever possible to minimize repeated network reads. Honor explicit requests for fresh analysis.

- Support scheduled incremental scans using each directory's configured schedule. If a previous scan of the same location is still running, postpone the scheduled scan until it finishes.
- At application startup, automatically run missed scheduled scans. Consolidate all missed scans for the same directory into one incremental scan.
- Apply the current Dry Run setting and all existing approval requirements to scheduled scans, including missed scans run at startup.
- After each scheduled scan, summarize new, modified, missing, duplicate and unidentified files. Include elapsed time, number of files examined, errors and estimated recoverable storage.
- Allow CSV export of scan summaries. Selecting a reviewable item in a summary opens its associated review category.
- Apply global and per-directory exclusions to scans and continuous monitoring. Retain database records for previously inventoried files that become excluded. Do not classify them as missing or automatically clean up excluded files or directories.
- Allow manual scans of an individual directory, a drive or the entire collection.
- Allow users to pause and resume scans. Save progress so interrupted scans resume from the last saved point after MediaOrganizer restarts.
- After the initial scan, focus routine scans on new or modified files. Offer a full rescan on request. Preserve user-reviewed identifications in both modes.
- Scan multiple drives concurrently with a configurable limit on the number of simultaneous drive scans.
- Allow separate concurrency limits per NAS or computer across its configured drives and shares.
- Skip unavailable drives, continue work on accessible drives and automatically retry unavailable drives at the configured interval. Preserve their inventory while offline.
- Allow encoding to continue while users scan and review other media. Provide independent resource limits for scanning and encoding to manage load on the computer and network storage.
- Treat inaccessible drives and incomplete scans as insufficient evidence of removal.

### Inventory and identification

- Inventory Source Drives, Plex Drives and Quarantine. Gather file paths, names, media characteristics and identification status.
- Reconcile the Plex Drives inventory in MediaOrganizer's SQLite database with Plex Media Server library records obtained through the Plex API. Identify files found only in the inventory and entries found only in Plex. Distinguish unavailable sources from confirmed discrepancies.
- Require manual review of conflicting records before counting an episode as verified.
- During normal operation, automatically request a Plex library refresh for files found on disk that Plex has not recognized. Group discoveries to avoid repeated refreshes for individual files. Allow manual refreshes only in Dry Run. Never refresh automatically during Dry Run.
- While Plex Media Server is offline, continue scanning accessible files, identifying media and comparing available information. Defer operations that require Plex verification until the server is available and verification succeeds.
- Use The Movie Database (TMDB) and TheTVDB APIs.
- When provider evidence conflicts, recommend TMDB for movies and TheTVDB for television during manual review. Manual corrections always take precedence over both providers.
- Support anime alternate titles and preferred English series names, including explicit TheTVDB series ID lookup.
- Store TheTVDB identifiers exclusively in SQLite. Omit them from filenames, directory names and embedded metadata.
- When enabled, consult OpenRouter only after ordinary parsing and metadata matching fail or leave the identification uncertain. Send only filenames and relevant identification information. Exclude directory paths and media contents. Validate suggestions against metadata. Suggestions never independently authorize media changes.
- Persist the likely identified title and status in SQLite rather than repeat identification each scan.
- Apply the adjustable identification thresholds below. Always require individual manual review of conflicting identification evidence, regardless of score. Preserve existing manual confirmations during review.
- Explain the evidence supporting each calculated match. Display manually confirmed identifications as **User Verified** in place of a calculated percentage.
- For uncertain identifications, save and present multiple plausible matches when available. Explain why the match is uncertain and require individual review. Show each candidate's poster, title, release year, synopsis and metadata provider.
- Allow the user to override an identification by entering a TMDB or TheTVDB ID directly.
- Protect manually confirmed or corrected identifications until the user explicitly changes them. Rescans and provider updates must preserve those decisions.
- Keep unsuccessful identifications in a dedicated Unidentified review category until resolved. This review status alone does not move files into Quarantine.
- Keep relevant information such as original/current paths, likely and accepted titles, movie year or series/season/episode identity, metadata provider/ID, identification confidence/status, uncertainty reason, user review status, timestamps, container, resolution, audio/subtitle languages, selected preset and quarantine status/reason. Preserve technical and track details needed for comparison. This list describes information needs, not a database schema.
- Distinguish physical files from content identity, and proposed actions from verified completed actions.
- Matching full-file SHA-256 checksums qualify files as exact duplicates. Different checksums do not rule out identical visual content. Filenames alone cannot establish a duplicate.

### Identification confidence

These initial defaults are subject to validation on representative test media. They govern identification only. All file operation approvals remain in effect.

| Confidence | Action when evidence is consistent |
|---|---|
| 95% through 100% | Automatically accept and reuse the identification. |
| 80% to below 95% | Present the recommended match for individual review, with alternatives when available. |
| 50% to below 80% | Present multiple plausible candidates when available for individual review. |
| Below 50% | Place the item in the Unidentified review category. |

### Visual duplicate confidence

Use these independently adjustable initial thresholds, subject to validation on representative test media.

| Visual confidence | Classification | Review |
|---|---|---|
| 99% through 100% | High-confidence duplicate | Eligible for batch quarantine approval |
| 95% to below 99% | Probable duplicate | Individual review required |
| 85% to below 95% | Possible duplicate | Individual review required |
| Below 85% | Insufficient evidence | Do not classify as a duplicate on this score alone |

- Highlight differences in runtime, opening credits, closing credits and scene order during comparison. Preserve the existing rules for distinct editions and conflicting episode orders.
- Suppress repeat duplicate recommendations for a pair the user confirmed as distinct until either file is modified.
- No duplicate score or exact checksum match authorizes automatic quarantine or deletion.

### Media integrity

- Skip files while they are being downloaded or modified. Consider a file stable only after it has remained unchanged for the configured interval (10 minutes by default). Apply the same rule to manual scans, scheduled scans and files discovered by continuous monitoring.
- Always exclude the download client's temporary work directory and all descendants from media scans, monitoring and cleanup. Permit only a read-only check for associated temporary files to establish download completion.
- For a download remaining in the root, require both conditions for completion. Its files must remain unchanged for the configured stability interval (10 minutes by default), and no associated files may remain in the temporary subtree. Unrelated temporary files do not block completion. If either condition cannot be verified, defer automatic cleanup.
- Run normal media integrity checks on stable files left in the download root, including files that failed PAR verification. If a file failed PAR verification but passes media integrity checks, require user approval before normal processing.
- Treat downloads moved to other configured Source directories as download-complete once they pass the configured stability interval. Normal integrity checks and approvals still apply.
- Check each video for playability during initial analysis. Detect missing video or audio streams and unexpectedly short durations. Account for the silent-film and no-dialogue exceptions in section 10.
- Compare unusually short videos with the expected runtime from metadata when available. Allow for legitimate short films and cartoons.
- Flag suspected incomplete downloads for review and automatically recheck them once stable before classifying them as unplayable. Explain each detected integrity problem and show the evidence supporting it.
- Cache integrity results for unchanged files. Recheck modified files once stable. Allow a thorough on-demand scan of selected files or directories even when cached results exist.
- When corruption is detected in an existing Plex file, notify the user and automatically search the source inventory for possible replacements. Leave the Plex file untouched. Any replacement requires explicit individual approval.
- Handle partially corrupted and completely unplayable files in the same Unplayable category. Do not keep a partially corrupted file as the preferred copy solely because no better copy exists. Existing quarantine approval and permanent deletion rules still apply.

### File tracking and identification history

- Recognize previously identified files renamed or relocated outside MediaOrganizer. Carry confirmed identifications forward when the same file is recognized at its new path.
- Flag uncertain relocations for manual review before transferring the previous identification. Preserve the prior record while the possible move is unresolved.
- Maintain a searchable history of previous filenames and locations for each active file independently of the 30-day activity log.
- Reanalyze modified video files while preserving manually confirmed identification information.
- Treat different content replacing a file at the same path as a new file. Do not inherit the former file's identification based on the path.
- **Identification reuse (Phase 3 review issue 8).** When a new copy is a certain content match for a manually identified file, automatically apply that confirmed identification to the new copy. Track the physical copies separately.
- Outside Quarantine, automatically remove a missing file's database record once a successful scan of its accessible location confirms absence and any possible relocation has been resolved. Never infer removal from an offline location or incomplete scan. Section 11 governs Quarantine removals.
- Allow the user to request reidentification or reanalysis for one file or a selected group. Preserve manual identifications until the user explicitly changes them.
- Remember manually rejected identification candidates for the corresponding file and suppress repeat suggestions on later scans. Let the user view and reconsider those candidates.

### Quality and editions for movies and TV

- Treat theatrical releases, director's cuts, extended editions, unrated versions and colorized versions as distinct content eligible for separate retention. Flag uncertain edition matches for review.
- Compare copies of the same edition for potential upgrades. A genuine 1080p source is a potential upgrade over a 720p Plex copy. Flag suspected artificial upscales for review and give them no automatic preference based on resolution.
- Consider compression artifacts, sharpness, noise and picture detail when recommending upgrades. An improved soundtrack alone can justify an upgrade recommendation.
- Present the evidence for review. Replacing an existing Plex file always requires explicit user approval.

### Combining tracks from copies of the same edition

- With explicit user approval for each combination, use video from one copy and audio, subtitles or both from another copy of the same edition. Approval to combine tracks does not authorize replacing a Plex file.
- For an approved combination, automatically correct a constant audio offset when confident in the correction. Verify that audio and any retained subtitles are synchronized with the selected video before accepting the combined output.
- If synchronization progressively drifts, suspend the combination for manual review.
- If either copy contains extra or missing scenes, reject the combination and flag it for review.
- If the combination fails, offer the best individual source as an alternative for the reviewer to consider.
- Protect both originals from deletion until the combined output passes verification and is confirmed in both its final filesystem location and Plex Media Server records. Apply the quarantine rules in section 11 to both staging originals.

## 6. Movie reconciliation

For movies in Source Drives:
- Determine whether the movie already exists in Plex.
- If Plex has the same edition of the movie, review source copies for removal or quarantine unless a better copy may exist.
- If Plex does not contain the movie, offer it for review and addition to the vetted movie staging/encoding workflow.
- Compare content and quality rather than assume the largest file, highest bitrate or highest resolution is necessarily best.
- Review duplicate source copies and select a keeper where appropriate.

## 7. TV reconciliation

- Use TheTVDB aired order as the default authority when episode numbering conflicts with filenames or other metadata providers. Preserve user-reviewed corrections.

- Identify series, season and episode using metadata; accommodate specials and nonstandard/year-based numbering.
- Compare Plex coverage with source media; identify missing episodes that sources can fill, missing seasons that sources can fill, and new season packs.
- Identify better source copies for episodes already in Plex (e.g. existing 480p versus incoming 720p).
- Group duplicate source episodes for review and removal/quarantine, including duplicates inside full season collections.
- Group TV episodes by series and season for review. Allow independent submission of any selection without waiting for other reviews.
- Treat distinct editions separately. Flag conflicting episode orders for review before classifying episodes as duplicates.

## 8. Naming and organization

### Moving approved media into staging

- Move approved source media to Movie Destination or TV Destination, as appropriate. Preserve its original source drive identity and path through staging and quarantine.
- Apply the transfer safeguards in section 12. For a move requiring a copy, remove the source only after successful destination verification. If verification fails, preserve the source. Dry Run previews the move without changing any files.
- Approval to stage a file does not authorize replacing an existing Plex file.

### Windows names

Preserve diacritics by default. When a name contains letters with diacritical marks, ask the user whether to substitute equivalent unmarked letters. Show the proposed spelling before applying it. Resolve resulting conflicts under section 2. Directory changes still require individual approval.

Replace colons with hyphens and remove other prohibited Windows characters from individual file and directory names. Check for naming conflicts after these changes. Never silently overwrite or truncate a name.

### Movies

- Before encoding, place the movie directly in `Movie Destination` using the source extension, for example `Movie Destination\Movie Name (2020).mkv`.
- Prefix alternative editions before encoding to avoid collisions, for example `Movie Destination\Directors Cut - Movie Name (2020).mkv`.
- For remastered, restored, international and television cuts, ask the user whether to apply the alternative edition naming convention.
- Keep TMDB identifiers exclusively in SQLite. Omit them from filenames, directory names and embedded metadata.
- For a single theatrical release, place the output directly in `Encode Destination\Movie`, for example `Encode Destination\Movie\Movie Name (2020).mp4`.
- When staging a theatrical release together with alternative editions, create a shared `Movie Name (2020)` directory. Put the theatrical file directly inside it and all alternatives in its `Other` subdirectory. Name each alternative `<Alternative Name> - Movie Name (2020).<ext>`. Use the actual output extension.
- When only an alternative edition is available, use the primary filename directly under `Encode Destination\Movie`, for example `Movie Name (2020).mp4`. Omit the edition prefix from the output and keep the actual edition identity in the inventory. The pre-encoding prefix still applies.
- If the theatrical release is already a standalone file in Plex and an alternative is discovered, notify the user for review. Leave the Plex file in place and do not propose reorganizing it.
- When the theatrical release was black and white, keep that version as the unprefixed theatrical file. Treat the colorized version as an alternative.

Example with multiple editions

```text
Encode Destination\Movie\Movie Name (2020)\
    Movie Name (2020).mp4
    Other\
        Directors Cut - Movie Name (2020).mp4
        Colorized - Movie Name (2020).mp4
```

### Before TV encoding
Use this directory pattern for ordinary and year-based seasons.
```text
<Series Name> (<Starting Year>) S<Season Number> E<Episode Count>
```
- Use two digits for season numbers through 99, three digits for seasons 100 through 999 and four digits for year-based seasons. Apply this rule to season numbers in filenames and directories before and after encoding.
- Use the full season episode count, padded to at least two digits. With 18 of 24 episodes available, use `Series Name (2020) S01 E24`.
- If the expected total is unknown, temporarily use `E00`, as in `Series Name (2020) S01 E00`. Once the total is known, propose the corrected directory name for manual verification.
- Name ordinary episode files like `S01E01-Episode Name.mkv`, using uppercase E and the source extension.
- For seasons with 100 or more episodes, use three digits for every episode number before and after encoding, starting with `S01E001-Episode Name.mkv` before encoding and `S01e001-Episode Name.mp4` afterward.
- Before encoding, place specials under the series directory, for example `TV Destination\Series Name (2020)\Season 00\S00E01-Special Name.mkv`.
- Manual verification is required before any directory name change.
- Example for cartoon shorts: `Looney Tunes (1929) S1938 E05`.

### After encoding / Plex
Under `Encode Destination\TV`, use the final Plex layout. Name the series directory with its starting year and ordinary season directories using the season numbering rule above. Use lowercase e in episode filenames and the actual output extension. Omit the series name and year from episode filenames.
```text
Series Name (2020)/
    Season 01/
        S01e01-Episode Name.mp4
    Specials/
        S00e01-Special Name.mp4
Looney Tunes (1929)/
    Season 1938/
        [the five encoded videos]
```
Use `Specials` for specials after encoding. Retain four-digit year-based seasons. Omit episode counts from Plex season directory names.

### Embedded metadata for processed files

- For every movie edition, set the embedded Title field to the English theatrical release name alone. Preserve the movie's release year in the dedicated Year field and keep edition labels in the separate edition note. Flag movies without an identifiable English theatrical release name for manual review.
- For TV episodes, set the embedded Title field to the English episode name alone. Flag missing English episode names for manual review.
- Set the embedded Year field to the episode's original air year. Continue to use the series starting year in directory names.
- Where supported, store the English series name, season number and episode number in their respective embedded metadata fields.
- Embed the following processing information in movie and TV outputs. Read it on later scans to help recover processing history after a database rebuild.
  - Original source filename, excluding the directory path. For combined outputs, record only the video source filename. Omit additional audio and subtitle source filenames.
  - Encoding date and HandBrake preset used, when MediaOrganizer actually encodes the video.
  - Original video resolution before processing.
  - Processing status indicating encoded, remuxed or passed through. Pass-through refers to unchanged media streams and still allows output metadata to be written.

- Embed a readable edition note in every alternative edition output, including MP4 and MKV files that use the primary filename. This applies to new encodes, remuxes and outputs that bypass re-encoding.
- Read edition notes during scans, including database rebuilds, and retain the edition in SQLite. Preserve user-reviewed corrections.
- Existing descriptive metadata and comments on outputs may be cleared. Leave unused fields blank or use them for MediaOrganizer information. Preserve the required fields above and the track language and playback settings required by section 10.

## 9. Encoding

### Phase 9 scope

Plan encodes, select presets and tracks, preview final output names and check for problems in a persistent Dry Run queue. Use synthetic fixtures for validation. Do not launch live encoding or quarantine. The execution and delivery requirements below describe future work.

### Phase 10 scope

Validate HandBrake presets, stream compatibility, subtitle timing, cut points and free space in Dry Run. Report uncertainty for review. Keep live encoding and quarantine deferred. No preview or successful check authorizes live processing.

### Phase 11 scope

Exercise HandBrake encoding, container remux, stream pass-through and output verification on isolated generated media. Preserve inputs, check metadata and stream integrity, and keep failed outputs separate from verified results. No production media, live queue actions, Plex delivery or quarantine are authorized.

### Phase 12 scope

Expand synthetic processing to exercise audio selection from multiple soundtracks, external English subtitles, anime subtitle defaults and variable frame rates. Apply the language rules in section 10. Verify the actual output and preserve generated sources and sidecars. Keep processing isolated from the desktop queue and real media.

### Phase 13 scope

Exercise generated SD through 4K material, surround audio, additional subtitle formats and frame rates, single episodes and multi-episode sources with at least three episodes. Verify scene order, sound, cut boundaries and selectable subtitles. Test individual combinations on matching editions, correct a known constant offset and hold ambiguous cuts, differing scenes, incompatible editions and progressive drift for review. Keep all processing inside the opt-in synthetic tests.

### Phase 14 scope

Connect an isolated desktop encoding queue to disposable generated inputs. Require fresh job approval, enforce Dry Run, verify capacity and preserve staging sources on interruption or failure. Exercise progress, independent pause controls, restart, notifications and a cancelable simulated shutdown. Leave normal application execution, production paths and quarantine outside this phase.

### Queue, verification and delivery

- MediaOrganizer manages the encoding queue and automatically launches HandBrakeCLI for approved jobs that require encoding outside Dry Run.
- Default to one active encode at a time. Let the user configure the maximum number of simultaneous encodes.
- Allow the user to pause the queue so active jobs finish and no new jobs start until the queue resumes. Separately, allow the user to pause an active encode immediately and resume it.
- Allow the user to reorder, prioritize and remove pending jobs. Preserve pending jobs across application restarts.
- When MediaOrganizer restarts, automatically resume a previously running queue and leave a previously paused queue paused. Resume only eligible jobs under the existing approval, Dry Run and filesystem revalidation rules.
- Resume interrupted encodes when supported. If resumption is unavailable, restart the affected encode from the beginning. Dry Run restrictions and filesystem revalidation still apply.
- Write encoded movies and TV episodes to Encode Destination using Plex naming conventions. Check playability, expected duration, resolution, audio tracks, subtitle tracks and encoding errors before accepting each output.
- Do not automatically transfer verified outputs into Plex. Final placement depends on the configured library structure and backup procedures. Replacing any existing Plex file requires explicit user approval.
- If encoding or verification fails, flag the job for review and continue processing the remaining eligible jobs. Preserve the source unchanged. If already quarantined, return it to its original TV Destination or Movie Destination location. Otherwise leave it in place.

### Unattended operation

- Prevent Windows from entering sleep mode while encoding, scanning or performing file operations.
- Keep processing when minimized. Use the Windows system tray when the user enables that setting.
- Provide quick access to processing status, pause, resume and exit from the system tray icon. The usual close prompt applies when exiting during active processing.
- If the user attempts to close MediaOrganizer during active processing, offer to minimize, pause processing or exit.
- When notifications are enabled, notify the user when the encoding queue finishes or encounters errors.
- Automatic shutdown is disabled by default. When enabled, shut down the computer only after all encoding jobs finish successfully and their outputs pass verification. An empty queue alone does not establish success.
- Wait for all active scans and file operations to finish before starting a 60-second shutdown countdown. Allow the user to cancel during the countdown.
- After each automatic shutdown, leave automatic shutdown disabled until the user explicitly enables it again.

### Encoding preferences

- Integrate with the user's existing HandBrake presets. The profile names below are generic labels for locally configured presets. For files requiring encoding, select the preset by output resolution and subtitle requirements.

| Output resolution | MP4 without subtitles | MKV with subtitles |
|---|---|---|
| 720p | `Profile-720p` | `Profile-720p-Subs` |
| 1080p | `Profile-1080p` | `Profile-1080p-Subs` |

- Downscale 4K sources to 1080p using `Profile-1080p` for MP4 or `Profile-1080p-Subs` for MKV with subtitles.
- For standard-definition sources, use `Profile-720p` for MP4 or `Profile-720p-Subs` for MKV with subtitles. Disable upscaling and preserve the original resolution.
- Bypass re-encoding when a file already meets the target resolution, video, audio, subtitle and container requirements and needs no trimming or splitting.
- Target H.264 Level 4.1.
- Default wrapper MP4; MKV when including a subtitle track.
- If only the container needs changing, remux the existing streams into the required container without re-encoding.
- Apply the same verification, staging, quarantine and cleanup rules to remuxed and already compliant files as to newly encoded files.
- Do not automatically re-encode all existing Plex media.
- Preserve desired soundtrack/subtitle options; do not sacrifice necessary tracks merely for a higher-resolution upgrade.

### Shared intro and outro in multi-episode TV files

Recognize both `S01e01e02-first name $ second name.<ext>` and `S01e01-e02-first name $ second name.<ext>`. The character separating the episode titles may be `$` or another special character. Match the titles to the episode numbers in order.

For two or more episodes with a shared intro and outro, skip episodes that already have satisfactory copies in Plex. Encode each needed episode separately between successive episode boundaries. Exclude the shared intro and outro from every output. For example, if Plex has satisfactory copies of episodes 1 and 3, encode only episode 2 from a file containing all three.

- If the filename does not reliably distinguish the titles, use TheTVDB to retrieve each title by series, season and episode number.
- Proceed automatically when confident in the split points. Require manual review before splitting whenever boundaries are uncertain, regardless of filename format. This includes ambiguous internal fades. Dry Run still prohibits encoding output.
- Retain 0.5 seconds of black at the beginning and end of each episode when available. If a boundary has less than 0.5 seconds of black, use the darkest frame of that fade as the cut point.

For example, two episodes with three boundary fades produce the following files.

| Episode | Encode interval | Output filename |
|---|---|---|
| 1 | Fade 1 to fade 2 | `S01e01-first name.<ext>` |
| 2 | Fade 2 to fade 3 | `S01e02-second name.<ext>` |

### Single-episode TV files

Remove the intro and outro when encoding a single-episode TV file. Preserve cold openings and story scenes during or after the closing credits. Trim automatically when confident about the boundaries. Flag uncertain cuts for review.

## 10. Language requirements

### General
- Require English spoken audio, or other-language audio with English subtitles.
- When normal English audio is available, retain only one normal English soundtrack. Prefer 5.1, then stereo. If neither is available, accept another normal English layout, including 7.1 or mono. Exclude all additional soundtracks, including the original-language track on dubbed titles.
- When multiple normal English tracks share the selected channel layout, automatically select the highest-quality track.
- When normal English audio is unavailable, prefer the original production language over other available dubs. The English subtitle requirement still applies.
- Always exclude commentary and descriptive audio tracks in every language.
- The selected HandBrake preset controls all audio encoding settings, including codec, channel mix and passthrough. The 5.1 and stereo preference applies to source track selection.
- For ordinary movies and TV series with English audio, omit optional English full-dialogue subtitles. When foreign-language dialogue occurs, enable the English forced subtitle track for those passages by default.
- For non-English audio, require English subtitles covering the full dialogue. Signs or forced snippets alone are insufficient.
- Prefer embedded subtitles. Accept a matching external subtitle file only when required English subtitles are missing from the embedded tracks.
- Accept any supported external subtitle format that can be included in the output MKV as a selectable track without burning it into the video. Include accepted tracks in the MKV.
- Flag files for manual review if external subtitles appear out of sync with the video.
- If required English subtitles are unavailable from both embedded and external sources, suspend encoding and flag the file for manual review.
- Retain English subtitles for the deaf and hard of hearing (SDH) only when English dialogue subtitles are needed and standard English dialogue subtitles are unavailable.
- All retained subtitles must remain selectable, including forced subtitles enabled by default. Never burn subtitles into the video, even if a preset requests it.
- Flag sources that already contain burned-in subtitles for manual review.
- Exceptions: works without dialogue, e.g. The Red Turtle (2016), need no subtitles; films released around 1930 or earlier may be silent and may not require spoken audio/subtitles. Year alone does not prove a film is silent.
- Require user confirmation the first time a silent-film or no-dialogue exception is proposed for a title. Save confirmed language exceptions and reuse them on subsequent scans.
- Flag unknown or ambiguously labelled tracks for review. Unidentified audio languages and suspected incorrect subtitle labels require manual review before encoding.

### Anime
Apply the general audio selection rules to anime, including the preference for the original production language when normal English audio is unavailable.

When English audio is available:
- Make English Signs and Songs the default when available. Otherwise leave all subtitle tracks off by default.
- As an exception to the general English-audio rule, retain English Full Dialog and Full Dialog Signs and Songs tracks when available.

When non-English audio must be selected:
- Make English Full Dialog Signs and Songs the default when available. Otherwise default to English Full Dialog when available.
- Include other English subtitle tracks subject to the general SDH rule.
- If required English dialogue subtitles cannot be identified or obtained, suspend encoding and flag the file for review.

## 11. Quarantine

**Phase 15 scope.** Exercise retention and restoration on disposable local files. Use simulated inventories and offline destinations. Keep permanent deletion, Plex delivery, automatic cleanup and real media outside this phase. The following production requirements continue to govern later work.

### Organization

- Separate movies and TV under `Quarantine Destination\Movie` and `Quarantine Destination\TV`. Within each, group files by reason, including `Duplicates`, `Unplayable`, `Existing in Plex` and `Encoded Originals`.
- When multiple reasons apply, store the file under its primary reason and record all applicable reasons in SQLite.
- If the media type cannot be determined, use `Quarantine Destination\Unidentified`.
- Include the original source drive identifier in the quarantine directory structure, even when the file passed through staging. Keep the full original path and the location immediately before quarantine separately for recovery.
- Preserve the series and season directory structure beneath the source identifier for TV episodes.
- If a filename collides when moving a file into Quarantine, automatically append a unique suffix without overwriting any file. Preserve the original filename in SQLite for restoration. Restoration conflicts still require user review.

### Originals after verified processing

- Move originals to Quarantine only after MediaOrganizer verifies the outputs, including remuxed and already compliant files. For combined outputs, protect both contributing originals throughout verification and quarantine. Follow section 9 if processing or verification fails.

| Original location | Encoded output pending Plex transfer | Original after verification |
|---|---|---|
| TV Destination | `Encode Destination\TV` | `Quarantine Destination\TV\Encoded Originals\<SourceID>` |
| Movie Destination | `Encode Destination\Movie` | `Quarantine Destination\Movie\Encoded Originals\<SourceID>` |

- After transfer, automatically remove the quarantined original without further approval only when every required replacement is verified both on disk in its final Plex location and in Plex Media Server records. Retain the original while either check is incomplete. This cleanup rule applies only to originals quarantined after verified processing, including remuxes and files that bypass encoding. It never runs in Dry Run.

- When replacing an existing Plex file, verify that the specific new output is present on disk and recognized by Plex. A matching title or path alone is insufficient. Retain the original and require manual review if the evidence could refer to the old copy.
- For a multi-episode source, verify each required output and check skipped episodes against both the MediaOrganizer inventory and Plex Media Server records. Matching records confirm a satisfactory skipped episode. Conflicts require manual review. Keep the original in place while any episode remains unverified, including when Plex is offline and verification is pending.
- If at least one new output was produced, move the multi-episode original to Encoded Originals once every episode is verified. If all episodes already have satisfactory verified Plex copies and no new output was produced, offer quarantine under Existing in Plex. Permanent deletion requires explicit approval.

### Review, restoration and deletion

- View Quarantine inside the application and filter by reason, date, original location, movie, series and season.
- Keep duplicates, unplayable media and files quarantined because they already exist in Plex indefinitely unless restored or explicitly approved for permanent deletion. The automatic cleanup rule for successfully processed originals does not apply to these files.
- For files quarantined for reasons other than successful processing, support individual and batch restoration or permanent deletion.
- Restore to the original location by default. Allow the user to choose an alternative destination.
- If a file already exists at the intended destination, pause restoration of that file for the user's decision. Do not overwrite it automatically.
- If the destination drive or share is unavailable, defer restoration until it is accessible. When the original location is accessible but its directory is confirmed missing, automatically recreate that directory as part of restoration.
- Continue restoring unaffected files in the batch. Keep unresolved files and their records in Quarantine.
- Before permanent deletion of a reviewed selection, require explicit confirmation showing the number of files and total storage space expected to be recovered.
- Collect and retain scan information, original/current paths, media details and reasons for quarantine.
- Reasons include unplayable video, duplicate content, already existing in Plex, and multiple copies across Source Drives; support other relevant reasons.
- Show why a file or series was moved, with reason(s) and supporting details; include date where known.
- After confirming a file has left Quarantine, delete its quarantine file record from SQLite. Retain the date, filename, action and reason in a separate activity log. This applies to restorations, deletions and confirmed external removals.
- A successful scan of the accessible Quarantine directory containing the file is sufficient to confirm external removal if the file is absent. An incomplete scan or inaccessible directory does not confirm removal.
- Dry Run must not pretend a proposed quarantine move occurred.

## 12. Human review and safe processing

- Revalidate previously approved operations against the current filesystem before executing them. Do not execute an operation that fails revalidation.
- If a file changes after approval, invalidate the affected approval and return the operation for review. Revalidate again before retrying or resuming after interruption.

- Present evidence and proposed changes, including questionable titles, comparisons, upgrades, duplicates, missing media and quarantine reasons.
- Group TV episodes by series and season. Group movies by title, showing all available copies and clearly distinguishing editions.
- Let the reviewer approve, reject, correct or defer individual items. Allow any number of selected items to be submitted independently, with no fixed batch size. Submission preserves all action-specific approval requirements.
- Automatically save incomplete reviews so the reviewer can resume after restarting MediaOrganizer.
- Keep deferred items available in a separate review category.
- Allow filtering pending reviews by action type, confidence level, source location and potential storage savings.
- Directory renames require explicit manual verification.
- No irreversible action based solely on an LLM or uncertain visual match.
- Prefer recovery via quarantine for rejected media. Apply the confirmation requirements in section 11.
- Keep proposed and executed operations distinct; verify results before declaring media operations completed.

### Storage and transfer integrity

- Outside Dry Run, automatically remove an incomplete encode or partial transfer only when safe resumption is impossible, all original inputs are confirmed intact and the temporary file is positively identified as belonging to MOP. Preserve uncertain files for review. Never infer ownership from an extension alone.

- Before starting an operation that consumes storage, check that the destination can accommodate it while maintaining its configured free-space reserve. If space is insufficient, warn the user, suspend the affected operation and continue unrelated work.
- Automatically resume an operation suspended for low space when there is enough room to complete it while maintaining the reserve, subject to the usual revalidation and Dry Run rules.
- When connectivity returns, resume interrupted file transfers where possible.
- Compare full-file SHA-256 checksums of source and destination for every network transfer and every transfer between different local physical drives, including uninterrupted, resumed and restarted transfers. For interrupted transfers within one physical drive, require a full-file checksum comparison or equivalent integrity check. Verification must succeed before marking the transfer complete or removing the source of a move.
- Automatically retry a failed file transfer up to three times after the initial attempt. If it still fails, require manual intervention. Keep transfer retries separate from periodic checks for unavailable drives.
- On a checksum mismatch, restart the transfer from the beginning if retries remain. Each restart counts toward the same three-retry limit.
- If verification fails or cannot be completed, preserve the source, keep the transfer unverified and report the problem. This check applies to file transfers, separately from verification of newly encoded media.

### Identification review tools

- From a review entry, allow the user to play the video in their preferred media player or open its containing directory in Windows Explorer.
- Provide embedded video previews within MediaOrganizer from several points throughout a file to help identify its content.
- Support side-by-side playback of two potential duplicates with synchronized positioning so the reviewer can seek in both videos together.
- Allow the reviewer to adjust the time offset between videos manually to align scenes when introductions differ, step through the comparison frame by frame and switch which video's audio is heard.
- Display each video's resolution, bitrate, codec, file size, duration, audio tracks and subtitle tracks alongside it.
- Let the reviewer select the preferred copy directly from the comparison screen. Any resulting file operations remain subject to the approval policy below.
- Allow manual metadata searches by title with an optional release year.
- After the user corrects a TV series identification, offer to apply the series correction to other matching episodes and seasons. Require approval before applying it. Preserve existing manual decisions unless explicitly changed, and retain individual review for uncertain matches.

### Approval policy

| Approval required | Operations |
|---|---|
| Individual approval for each item | Directory renames, existing Plex file replacements, combining media sources, resolving uncertain media identifications and reviewing probable or possible duplicates |
| Individual or batch approval | Standard file renames, moving confirmed or high-confidence duplicates or unplayable media into Quarantine, encoding jobs and restoring files from Quarantine |
| Individual or batch approval with explicit confirmation | Permanent deletions subject to review. For Quarantine, show file count and total recoverable space before confirmation. |

Batch approval cannot satisfy an individual approval requirement. Previously authorized automatic cleanup remains automatic under its existing conditions. Dry Run restrictions and fresh approval requirements in section 4 still apply.

### Activity logging

- Record all completed file operations, including renames, moves, copies, encodes, deletions and restorations. Mark an operation complete only after verifying its result.
- Record failed operations with the failure reason and associated error message. Exclude API keys from logs and exports.
- Record Dry Run operations separately from actual operations. Never count a simulated action as completed.
- Support CSV export and manual cleanup of activity log entries older than 30 days.
- Automatically purge activity log entries more than 30 days old. This age limit applies only to log entries. It never authorizes deleting media or active quarantine records.

## 13. Source directory cleanup

**Phase 16 scope.** Exercise the following rules only in a disposable fixture tree with simulated download timing and associations. Both desktop applications keep permanent cleanup disabled.

Download completion and successful PAR verification are separate conditions. Failed PAR verification alone does not exempt recovery files from automatic cleanup.

These rules apply to Source Drives. Excluded files and directories, including the contents of excluded directories, are protected from automatic cleanup. In Dry Run, show proposed cleanup actions without modifying files or directories.

- Apply the location-specific completion and stability rules in section 5 before automatic source cleanup. In the download root, a stable recovery file alone does not establish completion.
- Once these conditions are met during normal operation, automatically and permanently delete `.NZB`, `.PAR` and `.PAR2` files, including those in the download root. The temporary subtree stays excluded.
- Flag `.NFO`, `.SFV` and `.DIZ` files for review. Permanently delete them only after user approval.
- Flag possible sample videos for review. Permanently delete only confirmed samples approved for removal.
- Automatically delete an external subtitle file only after verifying that the output MKV successfully incorporates it as a selectable track.
- Delete accompanying source artwork after the associated media has been successfully processed and verified.
- Flag unused external subtitles and other accompanying files without a specific cleanup rule for review. Preserve them until deletion is explicitly approved.
- After successful processing, automatically remove empty source subdirectories. Always preserve configured Source Drive roots, even when empty. Do not remove remaining files to make a directory empty.

## 14. Testing and acceptance criteria

These requirements govern future testing. They do not authorize implementation or production access.

- Use only synthetic media and isolated test directories for initial testing.
- Simulate network failures, insufficient storage, interrupted transfers and database corruption. Verify the recovery behavior specified for each case.
- Verify that Dry Run makes zero changes to media files and directories, including Quarantine and encode outputs. Confirm that permitted SQLite updates persist and simulated actions remain separate from completed actions.
- Test visual duplicate detection against known duplicates, alternate editions and visually similar but distinct content. Treat false duplicate classifications as more serious than missed duplicates.
- On the representative test collection, require zero false positives among high-confidence duplicate classifications.
- At least 99% of the title identifications automatically accepted on the representative test collection must be correct. This measures observed accuracy across accepted identifications. The initial 95% confidence threshold in section 5 applies to individual decisions.
- Document and resolve every failed acceptance test before production deployment. Provide a formal test results report for user review.
- Measure LAN scanning throughput on a representative test collection before setting a minimum acceptable speed.
- Require successful testing and explicit user authorization before accessing production media, including read-only scans.
- Before any production filesystem changes, all identified safeguards for destructive operations must pass testing. Existing operation-specific approvals still apply.

## 15. Requirements review and phase approval

The user approved the requirements, workflows and screen mockups. Phases 1 and 2 are approved and merged, including the application foundation, settings, storage, recovery, activity logging and read-only inventory scanning. Phase 3 identification was approved and merged. Phase 4 comparison was approved and merged. Phases 5, 6 and 7 were approved and merged. Phase 8 validated isolated copies and was approved and merged. The read-only media authorization covers preparing and verifying the test collection. Phases 9–16 were approved and merged. Phase 17 is authorized for local synthetic checks. Wait for explicit authorization before Phase 18.
