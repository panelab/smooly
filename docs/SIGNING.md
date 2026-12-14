# Code signing (free, via SignPath Foundation)

smooly is signed with a free OV certificate from the **SignPath Foundation** program
for open-source projects, so Windows SmartScreen / "Unknown publisher" warnings go away.
Signing runs entirely inside the GitHub Actions release pipeline — no key ever touches
a developer machine.

## One-time setup

1. **Make the repo public** and add an OSI license (this repo uses MIT — see `LICENSE`).

2. **Apply to SignPath Foundation** (free OSS signing):
   https://signpath.org/apply — connect the GitHub repository. Approval is manual and
   usually takes a few days.

3. Once approved, in the SignPath web console for your organization:
   - Create (or note) a **Project** with slug `smooly`.
   - Create an **Artifact configuration** with slug `initial` that signs:
     - `smooly-<version>-setup.exe` — Authenticode.
     - `smooly.exe` inside `smooly-<version>-portable.zip` — Authenticode (nested).
   - Create a **Signing policy** with slug `release-signing` bound to the Foundation certificate.
   - Create a **CI user API token**.

4. In GitHub → repo → **Settings → Secrets and variables → Actions**:
   - Secret **`SIGNPATH_API_TOKEN`** = the SignPath CI user token.
   - Variable **`SIGNPATH_ORGANIZATION_ID`** = your SignPath organization id (GUID).

5. Tag a release: `git tag v1.0.0 && git push origin v1.0.0`.
   `.github/workflows/release.yml` builds the installer + portable zip, submits them to
   SignPath, waits for the signed artifacts, and publishes them to the GitHub Release.

## Before approval

Until SignPath approves the project, remove (or comment out) the **"Sign with SignPath"**
step in `release.yml` and change the **"Publish GitHub Release"** step to upload from
`dist/` instead of `dist-signed/`. Those builds are unsigned (SmartScreen may warn); switch
back once signing is live.

## Alternatives (also free for OSS)

- **SignPath Foundation** — recommended, used here (managed, no key handling).
- **Sigstore / cosign** — signs artifacts but is not Authenticode, so it does *not* remove
  Windows SmartScreen warnings.
- **Self-signed** — only useful for internal machines that trust your test cert.

# macOS: one certificate for every release

macOS remembers the Accessibility permission by the app's *designated requirement*. An
ad-hoc signature's requirement is a hash of that one build, so each update looked like a
new app: the old switch stayed on in System Settings but no longer applied, and users had
to remove smooly and allow it again. Signed with the same certificate every time, the
requirement is `identifier "com.smooly.app" and certificate root = H"…"`, identical across
releases, and the permission carries over. A self-signed certificate is enough for that
(Gatekeeper treats the app the same as before; a paid Developer ID would also add
notarization).

One-time setup:

1. `scripts/mac_signing_cert.sh` writes the certificate and its password to
   `~/.config/smooly-signing`. Back that folder up: a new certificate means every user has
   to allow smooly once more.
2. Store it as repository secrets:
   ```
   gh secret set MACOS_SIGNING_P12          < ~/.config/smooly-signing/smooly-signing.p12.b64
   gh secret set MACOS_SIGNING_P12_PASSWORD < ~/.config/smooly-signing/password
   ```
3. The release workflow imports it into a temporary keychain and `scripts/mac_bundle.sh`
   signs with it, printing the designated requirement. Without the secrets it falls back
   to ad-hoc with a warning.

The first release signed this way still asks once (the old entry matched the old ad-hoc
hash). smooly clears its own outdated entry with `tccutil reset Accessibility
com.smooly.app` before prompting, so users turn the switch on once and it then sticks
through every later update.
