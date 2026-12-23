# MOP — Media Organizer for Plex

MOP is a native desktop application in development for organizing movie and TV collections for Plex on 64-bit Windows 11.

## Planned features

- Identify movies and episodes and find gaps in a collection.
- Compare duplicate copies and review potential quality upgrades.
- Preview file renames and folder changes in Dry Run mode.
- Move approved titles into staging, verify transfers and check the resulting encodes.

## Project status

Phase 1 implements the native Windows shell and settings. The [approved workflows](docs/WORK_FLOWS.md) show the longer-term product. Phase 2 adds SQLite storage, recovery and activity logging. Phase 3 is on hold. No production release is available.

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
- **Review live mode** requires confirmation and saves the mode separately. The mode banner stays fixed when scrolling. **Switch to Dry Run** activates protection immediately, even when folders overlap. MOP opens conflicting startup settings in Dry Run so you can correct them in Locations. If the mode cannot be saved, a warning explains that protection applies to this session only. Imports preserve the current mode. **Start with Windows** is a separate per-user Windows change requiring confirmation. It is excluded from imports and exports.
- Settings use a versioned UTF-16 file named `MOP.settings` beside the executable, with a per-user fallback in `%APPDATA%\MediaOrganizer` for read-only installations. **Recovery** shows its location. Keep exports private because they include folder and tool paths. Export to a new filename.
- **Encoding** checks local Windows executable format and expected filenames without running utilities. Non-local tools remain unchecked. Availability does not establish version or preset compatibility.
- Version 1 settings load with the temporary path blank. Saving uses version 2. If startup settings cannot be read, retry, exit, restore an export or choose defaults. Replacement requires confirmation, preserves a backup beside the original and starts in Dry Run.
- Services display environment variable presence only. No service requests, scans, monitoring, media transfers, encoding or shutdown are active. Use synthetic paths for review. Media workspaces are placeholders.

## Review Phase 2

MOP uses the Windows SQLite library. The local Data Folder defaults to `%APPDATA%\MediaOrganizer`. On startup MOP creates a new `MOP.sqlite` only when none exists. A failed integrity or schema check opens Recovery and blocks normal database writes. MOP refuses to open a live database with multiple hard links. If the main file is missing but a SQLite companion file remains, preserve the entire folder for review. Settings remain editable.

- Under **Settings → Recovery**, change storage locations and restart to apply them. Existing data is not moved automatically. Use an isolated local test directory.
- Automatic maintenance checks shortly after launch and every 15 minutes while running. It backs up changed data once per local calendar day and keeps seven verified automatic snapshots per inventory in the configured folder. Manual backups have no age limit. Choose a new filename for each manual backup.
- Restore requires approval and a verified MOP backup. Rebuild starts an empty database after confirmation. Both preserve a separate `.previous.sqlite` copy in the Data Folder. If SQLite companion files prevent replacement, preserve the complete set for review.
- Use **Export decisions** to save independent `.mopdecisions` files. Import requires confirmation. Scroll through both decisions and choose **Keep saved** or **Use imported** for each conflict. A rebuild offers import. No scans run from the desktop application.
- **Activity** separates actual operations from simulations. Export the selected view to a new CSV. Both manual and automatic cleanup remove only activity older than 30 days. Protect all database files and exports as private data.

The storage test exercises isolated fixtures, backup rotation, corruption, restore, decision conflicts, CSV export and retention. The window suite covers recovery cancellation, the post-rebuild import offer, settings exports, a failed restore, activity records and long conflict reviews. The storage fixtures require hard-link support on the test volume.

### Scan work in progress

The separate discovery library is exercised by the synthetic `scan_discovery` test. It enumerates Source, Plex and Quarantine directories, skips temporary work and reparse points, and reports cancellation or unavailable roots. Semicolon-separated exclusions accept folder names, relative paths, extensions and wildcard patterns using `*` and `?`. A file old enough for the configured interval still needs download and integrity checks. Discovery does not update the inventory, classify missing files or change media.

See the [requirements](docs/REQUIREMENTS.md), [detailed design](docs/DETAILED_DESIGN.md), [decisions](docs/DECISIONS.md) and [open questions](docs/OPEN_QUESTIONS.md).

This is an independent project with no affiliation with Plex.

## License

MOP is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`).
