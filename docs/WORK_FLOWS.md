# MOP — Workflows and screen mockups

**Approved workflows and mockups • Phase 7 staging and recovery**

A TV season arrives in one file. Plex already has two of its three episodes. How do you add the missing episode without losing the source or replacing the episodes you want to keep?

Follow **North Pier** through screens 1–3 and 5–7. Screen 4 is a separate movie comparison. The titles, paths, images and results are illustrative. These are static mockups. The screens describe the approved product direction. The Phase 2 review covers storage, activity and read-only inventory scans. Phase 7 enables explicitly approved staging only. Encoding and quarantine screens still illustrate future work. The [requirements](REQUIREMENTS.md) and [decisions](DECISIONS.md) govern behavior.

| If you want to… | Start here |
|---|---|
| Check which directories MOP can use | [1. Settings](#screen-1-settings) |
| Find new, missing or unidentified files | [2. Scan summary](#screen-2-scan-summary) |
| Fill a missing episode from a shared file | [3. Season review](#screen-3-season-review) |
| Decide which movie copy to keep | [4. Compare copies](#screen-4-compare-copies) |
| See exactly what will change | [5. Live approval](#screen-5-live-approval) |
| Watch a job or resolve a delay | [6. Encoding queue](#screen-6-encoding-queue) |
| Find out why a source still exists | [7. Quarantine](#screen-7-quarantine) |

**Three separate decisions.** Selecting a preferred copy records a decision. Approving a live operation permits a specific change. Verifying an output establishes whether the original can move to Quarantine. Permanent cleanup has its own conditions.

## Screen 1. Settings

On first launch, MOP opens in **Light** with **Dry Run** enabled. In **Settings → Locations**, select incoming media and vetted Plex directories separately. Set the four processing locations below them. Select **Appearance** to switch to Dark. The comparison example shows that theme.

![Settings in Light mode with scan locations, safety checks and four processing destinations.](mockups/settings.png)

**Before leaving this screen**

1. Confirm the source and Plex folders refer to the intended storage, including mapped paths that may also appear as network shares.
2. Check the temporary work directory is excluded. MOP may check for associated temporary files without cataloging their contents.
3. Check the staging, output and quarantine locations. Keep them outside automatic source cleanup. If locations overlap, resolve the conflict before processing.
4. Test the service connections. A present credential and a successful connection are separate results. Only status and last successful connection time should be visible.

The picture uses short labels for readability. In the application you should be able to inspect the complete path before accepting it. Continuous monitoring and hardware acceleration start off. On later launches, check the mode banner because MOP remembers the last setting.

### Phase 2 recovery and activity

In **Settings → Recovery**, review the active database status, set the local data and backup folders, create a manual backup or restore a verified copy. Location changes take effect after restarting MOP. Confirm a rebuild only if you want an empty database. You can then import saved identification decisions. Enabled schedules can repopulate the inventory.

Open **Activity** to view actual operations or simulated media actions separately. A verified database backup made with Dry Run enabled is a real storage event. Export the selected view to CSV. Cleanup only affects log entries older than 30 days.

## Screen 2. Scan summary

In Phase 2 open **Library**. Leave **All configured folders** selected or use **Next** and **Previous** to select a configured directory or drive. Choose **Start scan** or **Full rescan**. **Pause scan** preserves progress until **Resume paused**. Reopen MOP after an interruption to continue automatically. Select a folder to page through saved files and inspect its summary. **Export summary** saves a CSV with the latest results for each root.

**All configured folders** shows the latest status and counts for examined, new and modified files, missing candidates and errors. Use **More folders** and **Previous folders** to page through four folders at a time. A missing candidate remains in the inventory. A confirmed move retains its original inventory ID even when the destination was scanned first. **History** and **Paths** show local dates and times. Searching for `été` in **Paths** also finds `Été` and preserves the recorded spelling.

Within the selected folder, open **Missing** or **Errors** for the latest scan. The rows are selectable so you can inspect long names. Use **History** to find a previous scan number, then **Details** to inspect its findings. **Paths** lets you search previous filenames and locations. Confirmed moves retain the same inventory ID. Uncertain matches remain separate for review. These views do not change media.

The following mockup illustrates the later analysis workflow. Basic inventory results appear before background visual analysis finishes. In this example the inventory is complete and comparison is 62% complete. The duplicate count and potential savings may still change.

![Overview with inventory results, background comparison progress and a missing episode ready for review.](mockups/scan-summary.png)

Choose **Review season** to open North Pier. Selecting **Compare copies** opens the movie workflow in screen 4. **Export CSV** saves the summary. Estimated savings are potential savings, not space already freed.

### What happens to incoming downloads?

| Observation | What MOP does |
|---|---|
| Associated temporary files still exist | Wait, even if the download has been unchanged for ten minutes. |
| Only unrelated temporary files remain | After the configured stability interval, treat this download as complete. |
| The temporary location cannot be checked | Defer cleanup. Continue other eligible work. |
| A download moved to a different Source directory | Apply the stability interval there, then run the integrity checks. |
| PAR verification failed but the video passes integrity checks | Show the evidence and ask for approval before processing the video. |

In live mode, completed and stable downloads qualify for automatic removal of NZB, PAR and PAR2 files, including in the download root. A PAR failure alone does not exempt those files. The excluded temporary subtree remains protected. Dry Run previews cleanup only.

### When a title is uncertain

Open **Identify titles**. Check candidate posters, years, summaries and the reason for uncertainty. Search by title and year, enter a provider ID or defer the item. A manual confirmation becomes **User Verified**. For a series correction, inspect the affected episodes before extending it to them. A conflicting identification always requires review.

In Phase 3, select **Review → Identify pending** after scanning. **Filter** cycles through pending, unidentified and other review states. Use **Previous file** and **Next file** to move through the selected group. Use **Search** with a title, optional year or `#` and a numeric provider ID. **Load poster** retrieves available artwork. **Reject** suppresses a candidate for the unchanged video. Open **Rejected** and select **Reconsider** to restore it. **Defer** saves the item for later review. **Review series** offers other eligible episodes one at a time after a series confirmation. Open **Compare** to review copies separately.

Choose **Select file** on each video, moving between files with **Next file** and **Previous file**. **Refresh selected** requests fresh results for that group and keeps verified decisions intact. **Deselect file** removes the current item. **Clear selection** resets the group. If a selected file has changed, clear the group and select the files again.

**Identify pending** retries an interrupted manual lookup with the original provider and search terms. **Rejected** includes prior rejections for the current revision even after changing searches. Reconsidering a historical entry lets it appear in a later search. It does not confirm a withdrawn record. If a rename changes the episode evidence, inspect the **Review required** filter, search again and confirm the appropriate result.

## Phase 6 desktop workflow

1. Keep **Dry Run** on. Keep the application, settings, database and backups outside media folders. If you change the Data Folder or backup directory, restart before reusing the previous location. In **Library**, scan Source and Plex folders. Identify the titles and resolve ambiguous matches in **Review**. Run **Compare → Analyze / resume** for picture and track evidence.
2. Open **Library → Coverage**. **Local review** reads the inventory without contacting Plex. **Check Plex** retrieves the server records and checks the scanned drives. **Stop** cancels the check without publishing partial coverage. If authentication fails, correct the environment credentials and restart. Only Dry Run offers **Refresh Plex** and asks for confirmation before requesting a server scan. Live mode groups automatic refreshes for unrecognized files. Recheck after the scan finishes.
3. Step between groups and copies. Use **Filter** to cycle through pending plans, deferred and rejected items, planned items, duplicates and upgrades. **Find next** searches the current filter by title, episode, path, status, confidence or displayed byte count. **Review title** opens the selected inventory item.
4. Inspect the proposed destination for each missing episode or new movie edition. Edit the filename if necessary. Keep its original extension. **Select item** saves a draft. Recheck Plex after a restart to recover matching selections. **Remove selection** removes one draft. **Clear selection** clears all drafts.
5. Select other rows as needed and choose **Save simulation**. MOP checks coverage again and records the selection in SQLite and simulated Activity. Select only one copy of each episode or movie edition. A collision or change prevents the batch from being saved. Remove the affected selection and submit the rest. **Defer item** and **Reject item** save review decisions only.

For the example below the Phase 6 selection is episode 02, with a single proposed staging path for the shared source. Boundary selection, quarantine and encoding remain future work.

## Screen 3. Season review

The file contains three episodes. The two middle columns show what is on disk in the Plex library and what Plex Media Server recognizes. Episodes 01 and 03 are satisfactory in both. Only episode 02 needs an encode.

![North Pier season review with two verified copies, one missing episode and an internal fade requiring review.](mockups/season-review.png)

1. Select **Review boundaries**. The amber marker is an extra fade inside episode 02. Preview the scenes around each proposed cut. Keep the internal fade as part of the story.
2. Confirm the illustrated interval from **10:18 to 20:42**. Keep half a second of black at each boundary where available, otherwise use the darkest frame. Exclude the shared intro and outro.
3. Confirm the episode title and output. The example uses English audio with no required subtitles. Only the middle episode is queued.
4. Save the selection or choose **Defer item**. You can submit this season independently of other review groups.

| Checkpoint | Example |
|---|---|
| Incoming source | `S01e01e02e03-Arrival $ The Beacon $ Home.mkv` |
| Staging directory | `TV Destination\North Pier (2020) S01 E03` |
| Planned output | `Encode Destination\TV\North Pier (2020)\Season 01\S01e02-The Beacon.mp4` |

The staging count is the full season count. The source remains one file until splitting produces the required output. If all episodes were already satisfactory, MOP would instead offer **Existing in Plex** quarantine with explicit deletion approval. If the disk and Plex records disagree, resolve the discrepancy before counting that episode as verified.

### Naming prompt

For a proposed name such as `Café Harbor (2021).mkv`, compare the original with `Cafe Harbor (2021).mkv`. Choose **Keep original**, **Use suggested spelling**, **Edit** or **Decide later**. If the unmarked spelling already exists, stop and resolve the collision. A filename decision leaves the embedded title unchanged. Each directory rename still requires individual approval.

## Screen 4. Compare copies

**Phase 4 review.** In **Library**, scan the isolated test folders. Open **Compare** to see exact copies. Configure local FFmpeg and FFprobe paths and select **Analyze / resume** to add visual matches. **Pause analysis** saves completed work. **Analyze afresh** requests new samples. Use **Analyze / resume** after a pause or restart to finish that request. You can continue to use Library, review titles and decide completed pairs during analysis. A pair awaiting fresh evidence must finish before it can be decided. A skipped file needs investigation before drawing conclusions.

Check the filenames, locations, sizes, title decisions and technical details on both sides. The evidence fields include matched samples, runtime differences and positions to check. Use **Prefer A**, **Prefer B**, **Mark distinct** or **Defer**. For conflicting evidence, resolve the conflict before choosing a preference. When more than one preferred copy remains, use **Choose final keeper** to resolve the remaining comparisons. **Show decisions** and **Reopen** reopen a saved pair. If an edit would create a circular preference, return the conflicting earlier decision to review first. All choices leave the media in place, including in live mode.

**Phase 5 playback.** Select **Review → Preview** for one file or **Compare → Compare video** for a pair. Choose **10%**, **50%** or **90%**, or drag a seek bar. Use **Unlink** to reposition one side. **Link** preserves the current difference. Adjust B by half a second per click, or reset the offset. Use **−1 frame** and **+1 frame** to pause and inspect adjacent source frames. Opening another selection replaces the previous viewer. While a seek is pending or has failed, the pictures clear and preference buttons stay disabled until a successful preview. The audio button cycles through the available sides and mute. **Open player** and **Show in folder** are available from Review and from the playback window.

**Quality review.** Run **Analyze / resume** and read the advice and picture measurements below the pair. Higher detail is favorable when noise and blocking remain comparable. Check language, subtitles and suspected upscales manually. Choose **Prefer A** or **Prefer B** in the viewer or on Compare. This saves a preference only. An upgrade recommendation cannot approve a Plex replacement.

The following approved mockup illustrates the comparison workflow. The current playback controls open in a separate native MOP window.

This separate example shows a **97% probable duplicate** in Dark mode. The confidence score concerns visual duplication. It does not measure which copy looks better.

![Dark comparison screen with two illustrated lighthouse frames, technical details, linked positioning, audio switching and preferred copy controls.](mockups/compare.png)

Use linked positioning to inspect corresponding scenes. Adjust the half-second offset, step a frame at a time and switch audio. Check actual picture detail and listen for commentary. If the scene order differs or the copies are different cuts, mark them distinct or defer the decision.

| Choice | Result |
|---|---|
| **Prefer A** | Keep the Plex copy as the preferred version. Review the source disposition separately. |
| **Prefer B** | Record the source as preferred and review its staging plan. Replacing the Plex file requires separate individual approval. |
| **Review track options** | Compare compatible tracks from the same edition. Combining sources requires individual approval and synchronization verification. |
| **Distinct editions** | Preserve the separate editions. Suppress repeat duplicate suggestions for this pair until either copy changes. |

A movie with required forced English translations uses selectable subtitles in an MKV. No subtitle may be burned into the picture. For an approved combination, protect both contributing originals until the new output passes all checks.

## Screen 5. Live approval

### Phase 7 desktop workflow

1. Use **Review live mode** only in an isolated workspace. Confirm the mode change, then open **Library → Coverage → Check Plex**. Select the eligible rows again. MOP saves live selections separately. After a restart, **Check Plex** restores matching selections for review. Neither draft type authorizes a move.
2. Choose **Review moves** and inspect each source and its destination. Choosing No cancels the submission. Approving all selections starts a new Plex check before staging. Resolve any matching temporary download work or failed media checks before retrying. Confirm a missing audio track only when the work is intentionally silent. The shared North Pier source moves once, with episode 02 recorded for later processing.
3. Open **Staging history** to see both paths, status and the number of failed attempts. Waiting jobs are checked automatically in Live mode. **Recheck and resume** triggers an earlier check. For an interrupted move that already reached its destination, choose **Verify published file** and review both paths. Confirmation allows MOP to retire a remaining original only after verification. If nothing reached the destination, select the source again in Coverage. Check **Activity** for errors and verified moves.
4. **Withdraw pending approvals** keeps originals and partial files in place. During a transfer, **Switch to Dry Run** lets you interrupt or wait. If you choose to wait, switch again when the transfer finishes. Verify the Dry Run banner before treating the workspace as protected.

### Longer-term mockup

Return to North Pier. **Review live mode** warns that enabling live operation permits filesystem changes, including approved automatic cleanup. Confirming the mode change leaves the earlier simulated actions awaiting fresh approval. The screen below shows the reviewer’s new live selections.

![Live approval showing two selected actions, source and staging paths, output and a warning that earlier Dry Run approvals have expired.](mockups/live-approval.png)

**Approve and run 2 actions** moves the shared file to TV Destination, then queues the selected episode. A transfer requiring a copy must verify the destination before removing the source. Network and cross-drive transfers require full-file SHA-256 verification. If staging fails, the dependent encode waits.

- **Cancel** closes this submission. The banner still shows Live mode. Use **Switch to Dry Run** to restore media protection.
- **Source changed** invalidates the affected approval. Inspect a new preview and approve it again.
- **Individual review required** means a batch selection cannot bypass the decision. Directory renames, Plex replacements and combined sources are examples.
- **Destination already contains the name** requires conflict review. Only quarantine entry permits an automatic unique suffix.

## Screen 6. Encoding queue

### Phase 9 Dry Run preview

1. Check **Settings → Encoding** for FFprobe, the HandBrakeCLI path and the four preset names. Set **Encode Destination** under Locations.
2. In Dry Run, save selected staging previews under **Library → Coverage**. This existing step rechecks Plex. Only selected episodes enter the queue. Saving a draft alone does not add a preview.
3. Open **Encoding**. Use **Previous** and **Next** to select a job. Set anime or cartoon short preferences, indicate required translations, or confirm that a work has no dialogue. For multiple dubs, enter the recognized original language code reported by FFprobe and select **Save language**. A confirmed no-dialogue exception follows that movie edition or episode across rescans, even after a preview is removed. Select **No dialogue** again to revoke it.
4. Select **Run preflight**. This checks the local inventory and files using the saved coverage decision. It makes no new Plex request. Review the source, proposed staging and output paths, operation, tracks, preset, title, year and any unresolved issues. Recheck Coverage if library contents have changed.
5. Move jobs earlier, later or to the top. Pausing blocks new preflight runs. **Stop preflight** cancels the current check without publishing partial results. Removing a preview leaves its staging selection intact. Save the selection again to restore the job.
6. Saved results are snapshots. Changing relevant settings clears previous results, including when detected at startup. Repeat preflight after changes to files, installed tools or preset contents. Nothing here creates an output, authorizes a move, or starts an encoder.

### Phase 10 Dry Run validation

1. In **Settings → Encoding**, choose an exported HandBrake preset JSON file and check that the four preset names match the export. Save settings. A missing export leaves other checks available.
2. In **Encoding**, run preflight on the saved Dry Run selections. Full-frame television analysis can take time. **Stop preflight** leaves the previous completed snapshot intact.
3. Read the selected streams and any conversion or compatibility warnings. Verify the container, resolution limits, audio and subtitle burn settings. An export check cannot verify how an installed encoder would actually run.
4. Compare candidate times against playback. Confirm cold openings, story scenes after credits, internal dark transitions and selected episode order. Review cues that cross cuts or fall outside the video. If frame gaps or ambiguous fades prevent a cut proposal, source timing checks cannot establish which episode contains the cues. Timestamps alone cannot prove that dialogue and subtitles match.
5. Review the per-output estimate, queue total, free space and configured reserve. Recheck after changes to files, tools, exported presets or storage. An incomplete estimate affects every job on the same volume. Check constant-quality settings, missing bitrates and passthrough fallbacks before relying on a total. These figures do not reserve storage.

The validation results remain simulations. This screen cannot encode, move or quarantine a file.

### Phase 11 isolated verification

1. Follow [the synthetic test instructions](../README.md#review-phase-11) in a dedicated local build directory. This is separate from the desktop Encoding screen.
2. Open the new `synthetic-{GUID}` directory. `Inputs` contains generated media. `Work` contains presets, intermediate files and diagnostic logs. Treat this entire directory as private.
3. Inspect `Verified/Movie` for six movies. Rain is a standalone colorized copy with the primary filename. River has a theatrical copy and a colorized copy under `Other`. Sunrise, Sea and Sky exercise pass-through, SD preservation and downscaling.
4. Inspect `Verified/TV/Harbor (2020)` for two seven-second episodes from one source. Each has half a second of black at both ends. The first has a gray image and a lower tone. The second has a white image and a higher tone. Toggle subtitles to check “First” or “Second” at about 1.5 seconds.
5. Deliberately invalid samples remain under `Work`. A failed case reports an error and leaves its work outside `Verified`. The remaining cases continue. Each run uses a new directory and leaves earlier results intact.

### Phase 12 isolated track review

Run the [isolated track tests](../README.md#review-phase-12) and inspect the new run's `Verified/Movie` directory. These short samples use a white image and different tones for each source track. The generated preset mixes the chosen source to stereo.

| Sample | Expected result |
|---|---|
| Surround and Quality | Choose normal English 5.1 ahead of stereo, then in a separate test choose the higher bitrate of two stereo tracks. Exclude commentary and descriptions. |
| Foreign | Choose Japanese over another dub and use external English dialogue from WebVTT. |
| Variable | Keep the 10 to 20 fps transition and include forced English translations from SRT. |
| Embedded | Prefer the embedded forced track despite a matching sidecar. |
| Signs and Quiet | With English anime audio, default to Signs and Songs when available. Otherwise leave all subtitles off. |
| Original and Fallback | With Japanese anime audio, default to combined dialogue and signs, otherwise full dialogue. |
| Accessible | Keep SDH dialogue when standard dialogue is missing. |
| Mixed | Keep embedded Signs and Songs selectable. Only the external English dialogue track should be on by default. |
| Missing and Shifted | Expect no output for missing, out-of-range, ambiguous or mistimed sidecars. The shifted sample stays inside the video but misses the expected first cue by one second. |

Expect eleven verified movies. The deliberately reversed cues and missing hearing-impaired flag in `Work/Accessible` are negative tests. Neither sample belongs in `Verified`.

### Phase 13 isolated format review

Follow [Review Phase 13](../README.md#review-phase-13). Each test prints the name of its own private run directory.

- In the processing run, check **Solo** and all three **Beacon** episodes under `Verified/TV`. Each seven-second file starts and ends with half a second of black. The main picture is gray, white or yellow by episode number. A red marker precedes a blue marker. Toggle the English subtitles and confirm only the corresponding episode label appears.
- **Brief** uses two 300 ms fades. Inspect the darkest-frame cuts in place of the usual half-second of black. Check that the cold opening, mid-credit and post-credit variants in `Work/Solo-1` are held before encoding.
- In the formats run, check **Standard** at 640×480 and 25 fps, **Wide** at 1920×1080 and 30000/1001 fps, and **Signal** at 1280×720 and 24 fps. Signal uses the larger picture and the smaller copy's 5.1 audio and selectable captions. A white square steps across the top of the image. The front left pulses coincide with four flashes. “Opening” and “Closing” accompany the first and last flashes.
- Confirm that changed colours, mirrored content, drifting audio, optional subtitles and misplaced cue text produce no verified combined output. The muted SD and HD test files stay under `Work`. The tests exercise simulated approvals only. Do not import these generated files into a production library.

### Phase 14 desktop sandbox

1. Build and open [MOPSandbox](../README.md#review-phase-14) in a private build directory. The first launch starts in Dry Run. The sandbox has its own SQLite database and no production library or service connections.
2. Choose **Enable sandbox**, confirm local writes, then **Add sample**. Wait for the generated 12-second movie and preset to pass preflight. No encode starts on this step.
3. Choose **Pause queue** before approving to inspect pending jobs. Review the staged source and output paths, then **Approve**. Add up to three samples. Use **Run first** or **Remove** to change the queue. Removing a row leaves its files intact.
4. Choose **Resume queue**. Watch progress or use **Pause job** and **Resume job**. Closing during processing offers minimize, pause or exit. After an interruption the next attempt restarts from the beginning. Switching to Dry Run requires new approval before further execution.
5. Choose **Open folder** on a verified job. Check the output under `QueueLab/Encode/Movie` and the intact input under `QueueLab/Movie`. A failed job remains available for review. A space wait retries automatically.
6. Optional controls change concurrency, notifications and tray behavior. **Simulate shutdown on success** starts a cancelable countdown after verified completion. Windows stays on.

After reopening, choose **Resume job** for each individually paused job. Other approved jobs can continue if the queue is running. If the sandbox cannot confirm its previous execution permission, it opens in Dry Run and requires fresh approval. This includes the first reopening of a queue saved by an earlier build without an execution permit.

### Future live workflow

The live queue shows the North Pier job in progress, an independently approved movie waiting for capacity, and a verified movie awaiting external transfer.

![Live queue with separate pause controls and examples of encoding, waiting and verified states.](mockups/encoding.png)

| Situation | Available action and consequence |
|---|---|
| You need the computer for another task | **Pause queue** lets running jobs finish. **Pause this job** pauses active work immediately. |
| A job is waiting for space | **View storage** shows the destination and reserve. The default reserve is 10 GB. Eligible work continues and the blocked job resumes when enough space returns. |
| The program restarts | Pending jobs persist. A paused queue stays paused. Recheck approvals, inputs and mode before resuming a running queue. |
| Output verification fails | Keep or restore the input in staging, flag the problem and continue unaffected jobs. Only positively identified, non-resumable MOP temporary files with intact originals qualify for automatic removal. |
| The output passes | Verify playability, expected duration, resolution, tracks, metadata and errors. Use **Open folder** to inspect the output awaiting Plex transfer. |

**The handoff is deliberate.** MOP holds verified outputs in Encode Destination. Final placement into Plex is a separate step. A successful encode alone cannot trigger permanent removal of its source.

## Phase 15 sandbox review

1. Follow the Phase 14 walkthrough through verification. Select **Quarantine** on the verified movie. Cancel first to check that the original stays in Movie. Confirm to move only that generated file into **Quarantine → Movie → Encoded Originals → LAB**.
2. Choose **Review** to see the reason, date, staging and quarantine paths and evidence. Reopen the sandbox and verify that the record persists. Enter Dry Run to verify that review remains available and restore is disabled.
3. Enable the sandbox and choose **Restore**. Confirm the destination. An occupied name stays untouched. After a conflict, choose **Restore** again. **Yes** retries the original location, **No** proposes the Alternative folder and **Cancel** leaves the file in Quarantine. Confirm the selected path before any move. The verified output remains in Encode. If the output is unavailable, the queue shows a pending check and retries while enabled.
4. Run the quarantine regression test for the other retention classes, TV coverage, multiple contributors, simulated offline shares, partial failures and interrupted restores. These cases use local disposable files. The following product mockup includes future Plex and cleanup controls.

## Phase 16 cleanup review

Run the [isolated test](../README.md#review-phase-16). The fixture operator moves generated outputs into a mock library. Missing episodes, stale records, duplicate matches and locked files keep originals in quarantine. Check that Dry Run leaves originals in place and that complete evidence releases all eligible contributors. Indefinite holds require separate confirmation of the selection, file count and recoverable space.

The download cases exercise temporary work, exclusions, review decisions, verified subtitles and artwork, and preservation of roots and nonempty directories. The test has no live Plex connection or desktop cleanup controls.

The regression cases deliver observations out of order, insert an unrelated movie with the same edition and resolve queued refreshes before dispatch. They also simulate an opaque temporary filename, changed artwork and a restart during deletion. Check that absent records clear, unchanged files return to retained status and changed or unavailable files stay protected. The test compares media tree listings and fingerprints across Dry Run previews.

## Phase 17 local workflow review

Run the [Release suite](../README.md#review-phase-17) with the synthetic option enabled. The cases below use generated files, a private database and injected service responses. No account or network share is needed. They verify separate parts of the workflow. The desktop does not yet run the entire sequence.

| Area | Local review and expected evidence | Remaining gap |
| --- | --- | --- |
| Naming and identity | `coverage` and `encoding_preview` check accented spellings, reserved names, target collisions, season counts, missing episodes, Specials and colorized editions. A changed library path prevents a match even when the title agrees. | Exercise all four spelling decisions and cross-item collisions through the final approval screens. |
| Approvals | `window` cancels the manual refresh prompt in Dry Run and checks that Live mode hides the button. `local_workflow` reopens a simulation, switches modes and checks that no transfer was authorized. `coverage` requires fresh staging approval. | The combined staging and encoding approval mockup remains separate from the production staging screen. |
| Monitoring | `local_workflow` subscribes to one generated folder, leaves another unmonitored and runs the normal incremental scan after a Windows notification. Check local and global exclusions, temporary work, file age and retained inventory. | The test owns the watcher. The desktop persists the preference but does not start a persistent watcher. |
| Service failures and refreshes | `identification`, `coverage` and `local_workflow` exercise authentication failures, retry delays, incomplete responses, connection history, failed planning, grouping and refresh permissions. `plex_cleanup` checks version evidence. | Local responses cannot validate Plex server version signals, permissions or path mapping across computers. |
| Optional assistance | `local_workflow` uses simulated costs. Test disabled and missing-model settings, unbounded requests, competing reservations, warning at 80%, the spending cap, delayed settlement and skipping resolved titles at reset. | No OpenRouter request is sent. Desktop connection testing, billing records, spending display, warning delivery and automatic retry are still pending. |
| Activity | `local_workflow` checks separate CSV exports, service failure details and the exact 30-day boundary after restart. `storage` and `quarantine_restore` exercise database and retention history. | Desktop Activity does not yet consolidate every isolated encoding and cleanup event. |
| Storage and interruption | `staging`, `staging_links`, `inventory` and `mode_conflict` check reserve limits, partial transfers, missing locations, links and conflicting paths. | SMB permissions, server quotas, disconnect recovery and first-pass and incremental LAN throughput remain unmeasured. |

For monitoring, check each notification against the exact paths, sizes, availability and stability flags. A second notification introduces a new file while a previously indexed movie becomes excluded. Retain that movie. A growing file changes size and keeps an old timestamp. Confirm one modification and defer it until the configured interval has elapsed. The fixture advances the scan clock without waiting ten minutes.

For the allowance, check the first balance before any request. Lower and raise the configured cap with outstanding charges, then retry unresolved titles under a different monthly limit. For service failures, verify that only fixed diagnostics appear after restart and export.

No local timing is a LAN acceptance threshold. The user deferred SMB, Plex test server access and LAN measurements. No Phase 18 acceptance data is used.

## Screen 7. Quarantine

North Pier has now been encoded. The original is protected under **TV → Encoded Originals → Source A**. The new episode is visible at its final location on disk, but Plex has not yet confirmed that version.

![Quarantine showing why episode 02 still protects the original even though episodes 01 and 03 are verified.](mockups/quarantine.png)

Choose **View evidence** to see which check is outstanding. **Check Plex records** reconciles the available information. A library refresh alone cannot establish that the new version arrived. When every required output is verified on disk and recognized in Plex, the eligible encoded original can be removed automatically in live mode.

### Other quarantine reasons

For duplicates, unplayable media and items already in Plex, use a different review path. These items do not expire.

1. Filter by reason, date, source, title or season. Select one file or a batch.
2. **Restore** offers the original location or an alternative. A filename conflict pauses that item. Offline storage defers it. Other restorations can continue.
3. **Delete permanently** shows the file count and total recoverable space for explicit confirmation. Cancel leaves the selected items intact.
4. After confirmed removal, MOP removes the quarantine record. A separate activity entry remains until the 30-day log purge. The purge never removes media.

## Phase 8 isolated validation

1. Use the private sample workspace. Keep source copies separate from the Plex fixture and start with empty processing destinations. Preserve the originals.
2. Verify the copies against the private SHA-256 manifest. Keep settings, the database and reports outside media folders and outside the repository.
3. Confirm **Dry Run**. Scan only the copied folders. Compare full and incremental results, check for unexpected changes and investigate any missing or excluded files.
4. Compare technical observations and filename evidence with independently reviewed labels before measuring accuracy. Flag ambiguous pairs and title matches for human review.
5. Keep live Plex and metadata lookups, production scanning and processing disabled until separately authorized.

### Reviewing uncertain files

- In **Review**, cycle the filter to **Playback issues** for files that failed sampling or have incomplete timelines. Check playback and the tool settings, then use **Analyze / resume** to retry. The warning does not establish that a file is corrupt.
- For a TV file with incorrect numbering, enter `=S06E13` for a single episode or `=S04E05E06` for two in the search box. Choose **Search**, verify the file and confirm the correction. Then search again for the series. This changes the database only. Existing verified titles require reconfirmation after a numbering change.
- For a speed-adjusted comparison, check both frame rates and the runtime difference. Compare corresponding scenes at the same fraction of each runtime and inspect the opening and closing credits for cuts before deciding.
- Compare video bitrate, overall bitrate, audio language and subtitle labels before selecting a preferred copy. Use playback to check differences in edits, picture quality and subtitle coverage. Leave uncertain pairs undecided.

## Review checklist

The initial review is complete. Retain these questions for future usability checks. Previously approved safety rules still apply.

| Screen | Question |
|---|---|
| Settings | Are the input, staging, output and quarantine locations easy to distinguish? |
| Scan summary | What would you want to open first after a large scan? |
| Season review | Can you see which episodes will be skipped and why the split needs attention? |
| Compare | Are linked playback, offset, audio and preferred-copy controls arranged in the order you would use them? |
| Live approval | Can you tell which files will move, which will be created and which actions still need approval? |
| Encoding | Is the difference between pausing one job and pausing the queue clear? |
| Quarantine | Can you identify the missing evidence without opening another screen? |

Related documents include the [detailed design](DETAILED_DESIGN.md) and [open questions](OPEN_QUESTIONS.md). Phases 1–16 are approved and merged. Phase 17 covers local synthetic workflow checks. SMB, test Plex access and LAN measurements are deferred. Phase 18 requires separate explicit approval.
