# Wayfinder release

The Android package declares `versionName = 1.0` and `versionCode = 1` in [app/build.gradle.kts](../android/app/build.gradle.kts). The wire protocol independently remains **TPATH/1**. Keep both unchanged for documentation-only edits.

- Record the Android package version and exact Wayfinder and base firmware revisions.
- Require paired-phone and watch acceptance, with background, reconnect, teardown and battery checks from [Testing](../03.%20Testing/TESTING.md).
- Include the [owner quick reference](../quick-reference.html) and any provider or hazard limitations.
- Publish only after the paired target and intended distribution artifacts are verified.
