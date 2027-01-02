# Asset and dependency provenance

Every third-party component or asset must be recorded here with source
and license before it enters the repo. No assets, names, or UI from
other games.

| Component | Source | License | Added |
|---|---|---|---|
| androidx.games:games-activity 4.4.2 | Google Maven (AndroidX) | Apache-2.0 | 2027-01-01 |
| androidx.appcompat:appcompat 1.7.0 | Google Maven (AndroidX) | Apache-2.0 | 2027-01-01 |
| Android Gradle Plugin 8.13.0, Kotlin Gradle plugin 2.2.10 (build only) | Google Maven / Gradle Plugin Portal | Apache-2.0 | 2027-01-01 |
| SQLite 3.55.0 amalgamation (fetched in CI by tools/fetch_sqlite.py, SHA3-256(sqlite3.c)=0ec0baba...d3156 verified vs sqlite.org/changes.html; also Python stdlib for P4 harness) | sqlite.org | Public domain | 2027-01-01 |
| Vulkan loader + headers (NDK/system libvulkan, P3) | Khronos / Android NDK | Apache-2.0 (headers) | 2027-01-01 |
| Launcher icon vector (skyline bars, slice 8ag) | Self-made in repo (drawable/ic_launcher_foreground.xml) | Project-owned | 2027-01-02 |
