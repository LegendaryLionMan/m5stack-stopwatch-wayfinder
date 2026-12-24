# Wayfinder release checklist

The Android package declares `versionName = 1.0` and `versionCode = 1` in [app/build.gradle.kts](../android/app/build.gradle.kts). The wire protocol independently remains **TPATH/1**. Keep both unchanged for documentation-only edits.

## 1. Repository & security setup

- [ ] Confirm Git author, default branch, visibility, and `LICENSE` (MIT; replace if distributing under different terms).
- [ ] Run `python tools/security_audit.py` (0 findings), `python tools/security_gate.py --profile stopwatch --offline --fail-on high`, `python tools/check_documentation.py`, and confirm `.agents/skills/` ↔ `.github/skills/` parity.
- [ ] Configure `RELEASE_TOKEN` in **Settings → Secrets and variables → Actions** and run `python tools/project.py sync-github --enable-discussions --enable-security --protect-main` when publishing to GitHub.
- [ ] Keep changes documented under `## [Unreleased]` in [CHANGELOG.md](../CHANGELOG.md); use [Git workflow](../04.%20Documentation/GIT-WORKFLOW.md).

## 2. Release-on-merge & blocking security gate

```mermaid
flowchart LR
  PR["Pull Request merged to main<br/>(CHANGELOG Unreleased)"] --> Auto["auto-release.yml<br/>(1-4 PRs: patch · 5+: minor)"]
  Auto --> RelPR["Open & verify release/vX.Y.Z PR<br/>(tag on merge commit)"]
  RelPR --> TagGate["release.yml: verify-tag<br/>(tag SHA == event SHA)"]
  TagGate --> SecGate["security-scan.yml<br/>(commit_sha pinned + SBOM)"]
  SecGate --> Pack["Publish release assets<br/>(SHA256SUMS + SLSA)"]
```

**Equivalent written flow:**
1. Merge a verified pull request with changes recorded under `## [Unreleased]` in `CHANGELOG.md`.
2. `.github/workflows/auto-release.yml` computes the SemVer bump, opens `release/vX.Y.Z`, waits for required checks, merges, and tags the merge commit.
3. `.github/workflows/release.yml` validates the tag SHA, runs `security-scan.yml` (exporting security report and CycloneDX SBOM), and publishes release artifacts.

## 3. Install safety warning

> [!WARNING]
> **Saved NVS Warning (`0x9000–0xDFFF`):** Flashing a merged image at `0x0000` is a **Fresh Install** and overwrites saved watch settings (brightness, Wi-Fi, alarm config). Stop and back up or confirm before running a Fresh Install on a configured watch.

## 4. Wayfinder release acceptance

- [ ] Record the Android package version (`versionName` / `versionCode`), Wayfinder commit, and Casio base firmware revision.
- [ ] Require paired-phone and C152 acceptance covering handshake, route/basemap decode, hazard lifecycle, background operation, reconnect, teardown, and battery checks from [Testing](../03.%20Testing/TESTING.md).
- [ ] Confirm [quick-reference.html](../quick-reference.html) matches shipped controls, [04. Documentation/header-banner.png](../04.%20Documentation/header-banner.png) is current, and `qa_screenshots/` reflects the active UI.
- [ ] Note any provider or hazard limitations clearly before publishing.
