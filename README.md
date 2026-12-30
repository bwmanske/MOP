# MOP — Media Organizer for Plex

MOP is a native desktop application in development for organizing movie and TV collections for Plex on 64-bit Windows 11.

## Planned features

- Identify movies and episodes and find gaps in a collection.
- Compare duplicate copies and review potential quality upgrades.
- Preview file renames and folder changes in Dry Run mode.
- Move approved titles into staging, verify transfers and check the resulting encodes.

## Project status

Phases 1–16 are approved and merged. See the [project roadmap](docs/ROADMAP.md) for completed milestones and proposed remaining phases. Phase 17 checks workflows with local synthetic fixtures. Phase 18 awaits explicit approval.

Phase 12 extended isolated tests to multiple soundtracks, subtitle defaults and variable frame rates. Phase 11 added isolated synthetic processing tests. Phase 10 added read-only validation of preset exports, streams, timestamps, proposed cuts and free space. MOP includes the Windows desktop shell, settings, SQLite storage, recovery, activity logging, read-only inventory scanning, title identification, duplicate comparison, synchronized previews and quality recommendations. Phase 6 added Plex coverage checks, grouped review and Dry Run staging plans. Phase 7 added approved staging moves and recovery. Phase 8 tested MOP against isolated copies of representative media. Phase 9 adds a persistent Dry Run queue for reviewing proposed encodes, tracks, output names and preflight issues. Live encoding and quarantine are deferred. The [approved workflows](docs/WORK_FLOWS.md) describe the longer-term product. No production release is available.

## Build and test

Use Visual Studio with Desktop development with C++, the Windows SDK and CMake 3.22 or later with support for your Visual Studio version. Run these commands from the repository root in PowerShell using an isolated, writable build directory.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\MOP.exe
```

The tests use synthetic data. The junction test requires a local NTFS build folder and PowerShell. It creates a temporary directory link to test aliases and removes it after the test. The window test runs a private copy of the executable in a new test folder, opens native windows and checks settings, restart, a second launch and the Dry Run warning. Run it in an interactive desktop session.

## Review Phase 1

- Open **Settings** with **Ctrl+,**. Select **Appearance** to preview Light or Dark. Use **Ctrl+S** to save or **Discard** to revert unsaved edits.
- In **Locations**, use **+ Source** or **+ Plex**, then select a row to edit its full path. Separate exclusions with semicolons. Select **Temporary work** to configure the subtree excluded from future scanning, monitoring and cleanup. It may be inside a Source folder. The safety panel checks configured paths and resolves local junctions, including missing leaf folders. It does not verify access to offline shares. **Scanning** edits the interval for the selected folder. **Limits** separates global limits from computer-specific limits.
- **Review live mode** requires confirmation and saves the mode separately. The mode banner stays fixed when scrolling. **Switch to Dry Run** works even when folders overlap. During staging, interrupt the transfer or wait for it to finish. The banner stays in Live mode until writes stop. MOP opens conflicting startup settings in Dry Run so you can correct them in Locations. If the mode cannot be saved, a warning explains that protection applies to this session only. Imports preserve the current mode. **Start with Windows** is a separate per-user Windows change requiring confirmation. It is excluded from imports and exports.
- Settings use a versioned UTF-16 file named `MOP.settings` beside the executable, with a per-user fallback in `%APPDATA%\MediaOrganizer` for read-only installations. **Recovery** shows its location. Keep exports private because they include folder and tool paths. Export to a new filename.
- **Encoding** checks local Windows executable format and expected filenames without running utilities. Non-local tools remain unchecked. Availability does not establish version or preset compatibility.
- Version 1 settings load with the temporary path blank. Versions 1 and 2 load with the preset export path blank. Saving uses version 3. If startup settings cannot be read, retry, exit, restore an export or choose defaults. Replacement requires confirmation, preserves a backup beside the original and starts in Dry Run.
- Services display environment variable presence only. Use synthetic paths for review. No service requests, continuous monitoring, transfers, encoding or shutdown are active.

## Review Phase 2

MOP uses the Windows SQLite library. The local Data Folder defaults to `%APPDATA%\MediaOrganizer`. On startup MOP creates a new `MOP.sqlite` only when none exists. A failed integrity or schema check opens Recovery and blocks normal database writes. MOP refuses to open a live database with multiple hard links. If the main file is missing but a SQLite companion file remains, preserve the entire folder for review. Settings remain editable.

- Under **Settings → Recovery**, change storage locations and restart to apply them. Existing data is not moved automatically. Use an isolated local test directory.
- Automatic maintenance checks shortly after launch and every 15 minutes while running. It backs up changed data once per local calendar day and keeps seven verified automatic snapshots per inventory in the configured folder. Manual backups have no age limit. Choose a new filename for each manual backup.
- Restore requires approval and a verified MOP backup. Rebuild starts an empty database after confirmation. Both preserve a separate `.previous.sqlite` copy in the Data Folder. If SQLite companion files prevent replacement, preserve the complete set for review.
- Use **Export decisions** to save independent `.mopdecisions` files. Import requires confirmation. Scroll through both decisions and choose **Keep saved** or **Use imported** for each conflict. A rebuild offers import. Saved schedules can repopulate the inventory.
- **Activity** separates actual operations from simulations. Export the selected view to a new CSV. Both manual and automatic cleanup remove only activity older than 30 days. Protect all database files and exports as private data.

The storage test exercises isolated fixtures, backup rotation, corruption, restore, decision conflicts, CSV export and retention. The window suite covers recovery cancellation, the post-rebuild import offer, settings exports, a failed restore, activity records and long conflict reviews. The storage fixtures require hard-link support on the test volume.

### Review inventory scanning

Use an isolated Data Folder and synthetic Source, Plex and Quarantine folders. Opening a verified version 1 or 2 database upgrades it transactionally to version 3. Older builds cannot open version 3. Back up any test data you want to use with an older build first.

- In **Library**, choose all locations or use **Next** and **Previous** to select a configured root. **Start scan** compares Windows file identities, change times, sizes and timestamps. It reuses verified hashes when the evidence is unchanged. **Full rescan** requests fresh attributes and SHA-256 verification for eligible files. Reading entire files can take substantial time on a share. Both preserve reviewed decisions and leave media untouched. **Export summary** writes the latest results per root to a new CSV. Keep this file private because it includes folder paths.
- Select a folder to open **Missing** or **Errors** for the latest pass. **History** lists past scans. **Details** shows findings by scan number, including uncertain moves and skipped links. In **Paths**, enter part of a filename and choose **Find path** to see recorded locations with their inventory IDs. Keep these records private.
- The progress display includes saved work from interrupted scans. It shows an estimate based on earlier inventory counts once enough information is available.
- Use **Pause scan** to save progress and **Resume paused** to continue. Paused roots stay paused across restarts. Closing MOP during a scan saves progress for automatic continuation. Completed subtrees are skipped and unfinished folders are enumerated again. A change to exclusions or stability settings starts a fresh pass.
- In **Settings → Locations**, select a Source or Plex entry. In **Scanning**, set its interval in minutes. Zero disables scheduling. Use 1440 for daily and 10080 for weekly. A newly scheduled root with no history is due immediately. MOP checks at startup and about every 15 seconds while open. Missed intervals coalesce into one scan per root. The retry interval applies to unavailable roots and access failures. Skipped links alone never trigger an automatic retry. If a root resolves to a different location, restore the original mapping and scan again. Quarantine is available for manual scans.
- Separate global and per-root exclusions with semicolons. Use folder names, relative paths, extensions or patterns with `*` and `?`. Temporary work is excluded. Reparse points are skipped. An observed file change restarts the waiting interval even if the modification date is old. An older file still needs download and integrity checks. An unavailable or incomplete root never establishes absence. Missing candidates are retained for review.
- **Limits** controls scan worker concurrency, CPU pacing and network read budgets. Zero bandwidth means unlimited. Different global and per-host limits can apply during selected hours, including overnight. MOP paces read requests and estimates metadata traffic. Actual network traffic also includes operating system and protocol overhead.
- Scans queue eligible videos for title review. Duplicate analysis, recoverable byte estimates and continuous monitoring remain inactive.

## Review Phase 3

1. Use isolated synthetic locations. Scan a Source or Plex folder in **Library**. Only stable, hashed videos from complete passes enter the review queue. After upgrading an older database, run a scan to populate the queue.
2. Open **Review** or **Library → Identify titles**. **Identify pending** processes the queue. Cached results work offline. A cache miss can contact TMDB for a movie or TheTVDB for a series. **Stop lookups** retains completed decisions and leaves unfinished work pending.
3. **Search** refreshes one file. Enter a title with an optional year or a numeric provider ID prefixed with `#`. A blank search uses the parsed name. For a group, choose **Select file** on each video and then **Refresh selected**. Use **Previous** and **Next** to inspect alternatives. **Load poster** requests available artwork. **Confirm title** records a User Verified decision. **Rejected** shows the current file revision’s rejection history across searches. **Reconsider** allows the candidate to appear again.
4. Use **Settings → Services** to inspect credential presence and provider test results. Tests in the development suite use simulated responses. Do not enter keys in the search box, configuration or source files. Dry Run allows metadata requests and local database updates. It leaves the media unchanged.

Use `tmdb#123` or `tvdb#123` to choose the provider explicitly when the inferred media type is incorrect. Confirm the returned match to save a correction. TheTVDB series lookup alone cannot verify missing episode numbers.

Confidence scores are provisional. Production acceptance still requires representative validation. Keep the database, backups, exports and test artifacts private.

## Review Phase 4

Use isolated synthetic videos only. Scan stable files in **Library**, then open **Compare**. Exact copies appear without running external tools. Configure local FFmpeg and FFprobe executables in Settings for **Analyze / resume**. Choose **Analyze afresh** to bypass cached samples. Compare the paths, technical details and timeline evidence before recording a preference. **Show decisions** lets you reopen a review. No comparison changes media.

The comparison suite uses simulated frames by default. For the optional decoder check, prepare three silent synthetic videos in a `generated` directory under the isolated build folder. Use `First.mp4` and `Unrelated.mkv` for different encodes of the same high-variation footage, and `Negative.mp4` for independent footage. Run `Release\compare_tests.exe --generated` from that build folder with both tools available.

## Review Phase 5

Use isolated synthetic videos and configure local FFmpeg and FFprobe executables. From **Review**, choose **Preview**, **Open player** or **Show in folder**. A blank external player setting uses the Windows association. **Compare → Compare video** opens an embedded two-copy viewer. Use the two seek bars, **Link** or **Unlink**, half-second adjustments, frame controls and the audio selector. Keeper choices record a preference only.

Run **Analyze / resume** to populate picture and track evidence. Recommendations are provisional. Review the actual footage, language requirements and subtitle coverage before deciding. An upgrade recommendation grants no replacement permission.

Run `Release\playback_tests.exe --generated` from the isolated build directory for the optional viewer checks. Use the same fixture layout as the comparison test, with a 32-second silent 192 × 144 MP4 at 4 fps, its 384 × 288 MKV transcode and a separate negative example. Prepare two more silent fixtures from the synthetic MP4 before running the viewer test.

```powershell
ffmpeg -nostdin -n -i generated\First.mp4 -an -c:v copy -output_ts_offset 10 generated\Offset.mkv
ffmpeg -nostdin -n -i generated\First.mp4 -an -vf "select='lt(t,16)+not(mod(n,2))'" -fps_mode vfr -c:v ffv1 generated\Variable.mkv
```

The viewer test covers selection changes, failed seeks and recovery, final frames, offset timestamps, variable frame rates, audio selection and stepping. Audible output needs separate validation.

## Review Phase 6

Open **Library → Coverage → Local review** for offline inventory review. Use **Check Plex** only with an authorized server. Settings reads `PLEX_URL` and `PLEX_TOKEN` from the environment. Use an HTTPS origin or HTTP on loopback. **Settings → Services** can test the connection. A completed coverage check in live mode may request a grouped Plex library refresh for disk-only files. In Dry Run refreshes always require a manual request.

Choose eligible rows and **Save simulation** to persist staging previews. A simulation never authorizes execution. The coverage tests use isolated files and simulated server responses. Run `ctest -C Release -R coverage --output-on-failure` in the build directory.

## Review Phase 7

Use only isolated fixtures. **Live mode can move originals.** In **Library → Coverage**, check Plex again, select eligible rows and choose **Review moves**. Confirm each source and its exact destination. Multiple selected episodes in one file share a move. MOP verifies copied bytes before removing the source. No encoding, quarantine or Plex replacement is included.

**Staging history** shows the original, destination, status and failed attempts. While Live mode is enabled, approved moves can resume after restarting. Withdraw pending approvals to prevent retries. Switching to Dry Run or restoring a database backup requires fresh approval for pending work. Live drafts return after a matching coverage check. Use **Verify published file** for an interrupted move that already reached its destination. Other review items need a new selection.

Configure FFprobe and FFmpeg for staging checks. MOP checks for associated temporary downloads and samples the video and audio before moving the original. A locked file waits. A missing partial restarts within the retry budget. A changed destination folder requires review.

Run `ctest -C Release -R "staging|coverage" --output-on-failure` in the isolated build directory. For a real two-volume fixture, run `.\Release\staging_tests.exe --second-volume <absolute-test-directory>` from that directory with a separate, empty test workspace on another volume. The tests use generated files and simulated Plex responses.

## Review Phase 17

Use a fresh private local directory and the Phase 14 tool prerequisites. See the [workflow review](docs/WORK_FLOWS.md#phase-17-local-workflow-review) for the distinction between desktop behavior and test-only simulations. No SMB share, API key, personal media or Plex server is required.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase17"
cmake -S . -B $build -A x64 -DBUILD_TESTING=ON -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release
ctest --test-dir $build -C Release --output-on-failure
```

## Review Phase 16

Use the Phase 14 prerequisites and a fresh private local build folder. The [cleanup walkthrough](docs/WORK_FLOWS.md#phase-16-cleanup-review) covers generated files and simulated Plex responses. Only the test executable performs these removals. Neither desktop executable enables Phase 16 cleanup.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase16"
cmake -S . -B $build -A x64 -DBUILD_TESTING=ON -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release --target cleanup_tests
ctest --test-dir $build -C Release -R "^plex_cleanup$" --output-on-failure
```

## Review Phase 15

Use a fresh private local build folder and the Phase 14 prerequisites. Follow the [quarantine walkthrough](docs/WORK_FLOWS.md#phase-15-sandbox-review). Only generated desktop movies and disposable test fixtures are supported.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase15"
cmake -S . -B $build -A x64 -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release
ctest --test-dir $build -C Release --output-on-failure
& "$build\Release\MOPSandbox.exe"
```

## Review Phase 14

Use an isolated local build directory with HandBrakeCLI, FFmpeg and FFprobe installed. Leave more than 10 GiB free. The commands below build the optional sandbox and run its automated desktop and recovery tests.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase14"
cmake -S . -B $build -A x64 -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release
ctest --test-dir $build -C Release -R "^(sandbox_queue|fixture_isolation|dry_preflight|encoding_preview)$" --output-on-failure
& "$build\Release\MOPSandbox.exe"
```

Follow the [sandbox walkthrough](docs/WORK_FLOWS.md#phase-14-desktop-sandbox). Only generated media and presets are supported. The sandbox accepts no arguments. Its queue persists under `QueueLab` in the configured build directory. Tests use separate directories. Keep all generated data private. Regular `MOP.exe` cannot run these encodes.

## Review Phase 13

Use the Phase 11 tools and free-space reserve. Run these commands from the checkout with a dedicated local build directory outside the repository.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase13"
cmake -S . -B $build -A x64 -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release
ctest --test-dir $build -C Release -V -R "^(fixture_isolation|synthetic_processing|synthetic_tracks|synthetic_formats)$"
```

The [format review walkthrough](docs/WORK_FLOWS.md#phase-13-isolated-format-review) describes the expected pictures, tracks and timing. Expect 13 verified processing outputs, 11 track selection outputs and 3 format outputs in separate private directories. Keep generated files outside version control.

## Review Phase 12

Use the same local tools and disk reserve as Phase 11. From the checkout, run the following in PowerShell with a dedicated build directory.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase12"
cmake -S . -B $build -A x64 -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release
ctest --test-dir $build -C Release -R "^(synthetic_tracks|synthetic_processing|fixture_isolation)$" --output-on-failure
```

The [track review walkthrough](docs/WORK_FLOWS.md#phase-12-isolated-track-review) lists expected results. The track test expects eleven verified movies and checks for rejected cue order, missing SDH flags and invalid sidecar timing. The two processing tests create separate private directories. Neither accepts a media path or personal preset.

## Review Phase 11

Use a dedicated local build directory outside the checkout. The optional test requires HandBrakeCLI, FFmpeg with libx264 and FFprobe. CMake searches PATH and the standard HandBrake installation directory. Leave the default 10 GB reserve available. Run from the repository root in PowerShell.

```powershell
$build = Join-Path $env:TEMP "MOP-Phase11"
cmake -S . -B $build -A x64 -DMOP_SYNTHETIC_PROCESSING=ON
cmake --build $build --config Release --target synthetic_processing fixture_tree_tests
ctest --test-dir $build -C Release -R "^(synthetic_processing|fixture_isolation)$" --output-on-failure
```

The isolation test checks directory replacement, junctions and path escapes. The processing test now creates thirteen verified outputs from generated inputs and rejects truncated video, swapped episode content and an incorrectly flagged subtitle track. Each run retains a new `synthetic-{GUID}` folder under the build directory for [inspection](docs/WORK_FLOWS.md#phase-11-isolated-verification). Keep generated files and tool logs private. The desktop application cannot start this test or execute the Dry Run queue.

## Review Phase 10

Follow the [Dry Run validation walkthrough](docs/WORK_FLOWS.md#phase-10-dry-run-validation). Supply an exported HandBrake preset JSON file in Settings → Encoding. Keep the export private. The application reads the export and uses FFprobe and FFmpeg for analysis. It never starts HandBrake from this workflow.

For the optional generated timing test, use an isolated Release build folder. These commands generate a synthetic video with three black intervals and run the tests against it. The test creates its own temporary preset and subtitle fixtures.

```powershell
ffmpeg -nostdin -v error -n -f lavfi -i "color=white:s=320x180:r=10:d=36,drawbox=c=black:t=fill:enable='between(t,2,2.95)+between(t,17,17.95)+between(t,32,32.95)'" -f lavfi -i sine=frequency=400 -t 36 -c:v mpeg4 -c:a aac -metadata:s:a:0 language=eng synthetic.mkv
$env:MOP_PHASE10_FFMPEG = (Get-Command ffmpeg.exe).Source
$env:MOP_SYNTHETIC_PROBE = (Get-Command ffprobe.exe).Source
ctest -C Release -R "dry_preflight|encoding_preview" --output-on-failure
Remove-Item Env:MOP_PHASE10_FFMPEG, Env:MOP_SYNTHETIC_PROBE
```

## Review Phase 9

See the [Dry Run queue walkthrough](docs/WORK_FLOWS.md#phase-9-dry-run-preview). The Encoding page simulates saved Coverage selections. Run preflight to inspect proposed tracks, preset, paths and review reasons. Preflight uses local evidence. It cannot execute an encode or approve a transfer.

The encoding_preview test normally uses simulated stream records. For an additional FFprobe check, run these PowerShell commands in an isolated Release build directory with FFmpeg and FFprobe available. The first command creates a short synthetic test input.

```powershell
ffmpeg -nostdin -v error -n -f lavfi -i testsrc2=size=320x180:rate=24 -f lavfi -i sine=frequency=400 -t 2 -c:v mpeg4 -c:a aac -metadata:s:a:0 language=eng synthetic.mkv
$env:MOP_SYNTHETIC_PROBE = (Get-Command ffprobe.exe).Source
ctest -C Release -R encoding_preview --output-on-failure
Remove-Item Env:MOP_SYNTHETIC_PROBE
```

## Review Phase 8

Use a separate test workspace, application database and backup location. The [validation workflow](docs/WORK_FLOWS.md#phase-8-isolated-validation) describes the initial offline checks. Keep the sample, original paths, expected results and all identifying reports private.

See the [requirements](docs/REQUIREMENTS.md), [detailed design](docs/DETAILED_DESIGN.md), [decisions](docs/DECISIONS.md) and [open questions](docs/OPEN_QUESTIONS.md).

This is an independent project with no affiliation with Plex.

## License

MOP is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`).
