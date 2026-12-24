# Auto update

How Quarry finds out about a new release, and in the Windows Standalone how it installs one.
The rules live in `Quarry/Source/Components/UpdatePolicy.*` (pure string logic, tested in
`Tests/update_policy_test.h`), the Windows I/O in `UpdateInstaller.*`, and the banner in
`UpdateCheck.*`. Releases are published to `owenpkent/Quarry` by `tools/release`.

## Who does what

| Build | Behaviour |
| --- | --- |
| Windows Standalone | Full flow: check, download, verify, silent install, relaunch. |
| Plugin (VST3 or AU, in any DAW) | Notify only. The banner says to close the DAW and run the installer, with a link to the release. |
| Any non-Windows build | Notify only, with the link. |

The check itself is the same everywhere and uses a strict comparison: a release is offered only
when its tag is strictly greater than the running version. An equal or older release, or a tag
that is not exactly `vX.Y.Z`, is ignored. (The inherited check used to offer any tag that merely
differed, which would have offered an older release.)

## The flow (Windows Standalone)

1. `GET https://api.github.com/repos/owenpkent/Quarry/releases/latest` on a worker thread (5 s
   timeout, 1 MB cap). Drafts and prereleases are ignored. Runs at launch unless the user turned
   off "Check for updates at startup" in the settings menu; "Check for updates" always works.
2. If the tag is newer and both release assets are present, the banner shows the version, the
   first line of the release notes, and **Install** and **Later**. Later hides the banner for the
   session.
3. Install downloads `QuarrySetup-X.Y.Z.exe.sha256` (cap 1 KB), then the installer (cap 300 MB,
   also rejected up front if Content-Length is larger) into a fresh `QuarryUpdate-<random>`
   folder under the user's temp directory, showing progress. Redirects are followed by hand, at
   most 5, and every hop is checked against the URL allowlist before any connection is made.
4. The installer file is opened with `GENERIC_READ` and `FILE_SHARE_READ` only and that handle is
   kept until the process exits, so nothing can write to, rename or delete it. Only then is it
   hashed (SHA-256, through that handle) and compared to the published hash. A mismatch deletes
   the file and stops.
5. The file's version resource must read exactly `X.Y.Z.0`.
6. The embedded Authenticode signature is verified with `WinVerifyTrust` (generic verify v2, no
   UI, revocation checked for the whole chain except the root), through the same pinned handle.
   The signer certificate's SHA-1 thumbprint must be in the accepted list and its subject common
   name must be exactly `OK Studio Inc.` (`isAcceptedSigner` in `UpdatePolicy`). Anything else,
   including a failed verification, deletes the file and stops with "Could not verify the
   installer". The result, thumbprint and name seen are logged.
7. The Restart Manager is asked which processes have
   `%CommonProgramFiles%\VST3\Quarry.vst3\Contents\x86_64-win\Quarry.vst3` loaded. If a host does,
   nothing is launched and the banner says "Ableton Live has the Quarry plugin loaded. Close it,
   then choose Install again." (the name is whatever the Restart Manager returns). Install again
   reuses the already verified, still pinned file.
8. If a take is being recorded or transcribed, or a Sample page capture is running, the user is
   asked to confirm, since quitting loses it. Quarry has no project file, so that is the only
   unsaved work. Cancelling aborts the install.
9. The installer is started and the app quits through `JUCEApplicationBase::systemRequestedQuit()`,
   the same path as closing the window. The banner reads "Installing. Quarry will restart."
10. The installer waits for our process to exit, installs, and relaunches `Quarry.exe --updated`
   unelevated. The standalone shows "Updated to Quarry X.Y.Z".

Only one standalone Quarry runs at a time (`Quarry/Source/StandaloneApp.cpp`), which the
relaunch has to live with. The installer starts the new `Quarry.exe` only after the old process
has exited, and the old one gives up its claim as the last thing it does, so the new one finds
nothing in its way. If a Quarry that holds the claim has no window (it is still starting, or
still closing), a new launch waits up to three seconds for it to go, and if it is still there
says Quarry is already open instead of opening. A Quarry
started by hand while the installer is working is the one that stays: the installer's relaunch
brings that window forward and goes away, so the "Updated to Quarry X.Y.Z" line is not shown.

If the installer finds the VST3 binary locked by a host anyway (a host opened between step 6 and
the install), it does not install and relaunches `Quarry.exe --update-blocked`. The standalone
shows "Update not installed: a DAW had the Quarry plugin loaded. Close it and choose Install
again.", fetches the release again, and adds the Install button to that message.

Errors are short strings in the banner ("Download failed", "Checksum did not match", "Installer
version did not match", "Could not verify the installer", "Could not start the installer") with the detail written through
`juce::Logger::writeToLog`.

## The contract with the release script and installer

- Tag `vX.Y.Z`, strictly `^v\d+\.\d+\.\d+$`. No prerelease suffix. Only stable tags are acted on.
- Assets `QuarrySetup-X.Y.Z.exe` and `QuarrySetup-X.Y.Z.exe.sha256`, matched by exact name. Any
  other asset (the SBOM, say) is ignored.
- The `.sha256` file is exactly `<64 lowercase hex>  QuarrySetup-X.Y.Z.exe` and a trailing
  newline (sha256sum format, two spaces). The reader accepts upper or lower case hex, and a `*`
  in place of the second space, and rejects anything else: another name, extra lines, extra bytes.
- The installer's FileVersion resource is `X.Y.Z.0`.
- Launch: `ShellExecuteExW`, verb `open`, parameters
  `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS /COMPONENTS="mainapp" /WAITPID=<pid> /RELAUNCH`,
  with `"mainapp,plugin"` when `%CommonProgramFiles%\VST3\Quarry.vst3` exists.
- The installer relaunches `Quarry.exe --updated` unelevated, or `Quarry.exe --update-blocked`
  when it finds the plugin binary locked.

## Allowed download hosts

`github.com`, `objects.githubusercontent.com` and `release-assets.githubusercontent.com`, over
https, with no userinfo and no port other than 443, compared as an exact host (so
`github.com.evil.example` and `evilgithub.com` fail). `api.github.com` is used for the release
query only and is not a download host. The signed query string on a redirect is passed to the
network layer untouched (`makeRawUrl`), because `juce::URL` would turn a `+` in it into a space.

## Threat model

| Threat | Stopped by | Not stopped |
| --- | --- | --- |
| Corruption in transit, truncated download | Length checks and the SHA-256 | |
| Tampering with the asset on the CDN or by a proxy that cannot also change the hash file | SHA-256 against the published file, TLS | |
| Redirect or URL pointing at another host, plain http, userinfo tricks | Host allowlist on every hop, https only, 5 hop limit | |
| Oversized or endless download | 300 MB cap on Content-Length and on bytes read, 1 KB cap on the hash file | |
| Old installer renamed to look new | FileVersion must equal `X.Y.Z.0` | |
| Downgrade to an older release | Strict greater-than comparison, strict tag format | |
| File swapped between check and run | Handle held with read-only sharing, hash taken through it | |
| Release notes carrying control or direction-changing characters | Sanitizing (control characters, bidi overrides, 4000 char cap), notes shown as plain text | |
| A host holding the plugin makes the install half-succeed | Restart Manager check, installer's own check | |
| Someone who controls the GitHub release (stolen account or token) publishes an installer and a matching hash | The signer check: the installer must be signed by the pinned OK Studio Inc. certificate | |
| An installer signed by some other, even valid, certificate | Thumbprint and common name must match | |
| An installer signed with a certificate that has since been revoked | Revocation check on the chain | |
| Someone who also holds the signing token (or its PIN) | Nothing | They can sign a malicious installer. |
| A malicious update shipped through a build the user already trusts | Nothing | The accepted list lives in the client, so it is only as safe as the last release. |

A hash published beside the binary protects against corruption and against tampering with the
asset alone. It does not protect against anyone who can edit the release, because they can
replace both files. The signer check closes that: the signature cannot be made without the
certificate's private key, which sits on a hardware token and never in the repository or the
release pipeline.

If the revocation servers cannot be reached (offline, a captive portal, a firewall), the
signature check fails and so does the install, with "Could not verify the installer". This is
deliberate: the check fails closed. Choosing Install again once the network is reachable works,
though the file was deleted, so it downloads again. The signed timestamp keeps
an installer signed in time valid after the certificate expires; revocation is still checked.

## Certificate renewal

The accepted thumbprints are a list in `UpdatePolicy.cpp` (`acceptedSignerThumbprints`). The
client only trusts what it already knows, so a renewal takes two releases:

1. Ship a release, signed with the current certificate, whose list contains both the current
   and the new thumbprint.
2. Once users have updated to it, sign later releases with the new certificate. Only then drop
   the old thumbprint, in a release signed with the new one.

Signing with the new certificate before step 1 has reached users means their installed copy
refuses the update and they have to download the installer by hand. If the common name changes
with the certificate, `expectedSignerName` needs the same two-step treatment.

## Why the plugin only notifies

A plugin runs inside the DAW. The installed VST3 is a file the DAW has loaded, so replacing it
needs the DAW closed, and the plugin cannot restart a DAW or know which project the user has
open. Quitting a host from inside a plugin is not something it may do. So the banner says what
to do ("Close your DAW, then run the installer") and links to the release. The Standalone, which
owns its process, can quit and be relaunched.

## Why the verb is `open`, not `runas`

The installer is uninstallable (Add/Remove Programs, fixed `AppId=Quarry`). An update runs over
the existing install with the same `AppId`: Inno reuses the install folder and overwrites the
previous version's files, and settings are not in the install folders, so they are kept. The
uninstaller removes the app folder and the VST3 bundle only, refuses to run while Quarry or a
DAW has one of them open, and leaves everything under AppData and Documents. A file counts
only if this installation put it down (recorded as `InstalledStandalone` and `InstalledVst3`
under `HKLM\Software\OK Studio\Quarry`), so a standalone-only install is not held up by a DAW
using a Quarry.vst3 that came from somewhere else, nor a plugin-only install by a running
Quarry.exe it did not install.

The installer asks for administrator rights itself (Inno Setup, `PrivilegesRequired=admin`). If
Quarry launched it with `runas`, the installer would run as the child of an elevated launcher
and its `runasoriginaluser` relaunch would start Quarry elevated. With `open`, Setup starts
unelevated, raises its own UAC prompt and keeps an unelevated first instance, which is the one
`runasoriginaluser` uses, so the relaunch comes back unelevated. The cost is that the UAC prompt
appears after Quarry has already quit: if the user declines it, nothing is installed and Quarry
stays closed until it is started again. The "Install cancelled" message only covers a launch that
Windows itself refuses.

## Settings

"Check for updates at startup" (default on) is stored in `Quarry/QuarryUpdate.settings` in the
user's application data folder, shared by the Standalone and plugin instances.

## Not verified here

There are no Quarry releases yet. What has been checked:

- The policy functions, by the unit tests (`Tests/update_policy_test.h`).
- The redirect handling and download, against a real asset on another public GitHub release
  (`Tests/update_network_test.h`, run with `QUARRY_NET_TESTS=1`): github.com redirects to
  release-assets.githubusercontent.com, the signed query string survives, and the file arrives.
- The installer compiles with the silent-update code.
- The signer check, against a Microsoft-signed file and an unsigned one
  (`Tests/update_signature_test.h`), not against a Quarry installer, because no signed release
  exists yet.

Not yet exercised: the installer's `/WAITPID` wait, its plugin-lock check and relaunch, the
Restart Manager check against a real host, and a whole update from one release to the next. The
manual checks are in the Windows release checklist in `PACKAGING.md`.

## Code signing

The release script signs the Windows binaries and the installer with the OK Studio Inc. EV
certificate (SHA-1 thumbprint `fc22b5221318f3f3f6b3eb2d969d7f99091557bf`, SHA-256 digest, RFC 3161
timestamp from `http://timestamp.digicert.com`). The code is `tools/release/sign.py`.

- The key is on a hardware token. Plug it in before `release.py build`; its client software will
  prompt for the PIN. Use a normal (not elevated) shell, as the token is invisible to admin
  processes. signtool.exe comes from the Windows SDK.
- Order: build, sign `Quarry.exe` and the VST3 binary, compile the installer (Inno signs the
  uninstaller and the installer as it does), check the installer's signature, then write the
  `.sha256`. The hash is of the signed installer, which is what the updater checks.
- `release.py build --no-sign` skips signing for a local dry run, with no token needed. The
  output cannot be published.
- `release.py publish` checks the installer on disk with `Get-AuthenticodeSignature` and
  `signtool verify /pa`, and refuses unless it is validly signed by the pinned thumbprint.
  `--allow-unsigned` overrides that, for an emergency only.
- The uninstaller is signed too. Inno embeds it in the installer, so signing the installer
  afterwards does not reach it. `compile_installer` passes ISCC `/DSignUninstaller` and a
  `/Squarrysign=<signtool sign ...> $f` command built from `sign.sign_command` (same thumbprint,
  digest and timestamp), and `quarry.iss` then sets `SignTool` and `SignedUninstaller=yes`. With
  `--no-sign` neither argument is passed and the script compiles without them. Inno signs the
  installer with the same tool, so `release.py` only checks the result and signs the installer
  itself only if that check fails. The path to signtool is quoted with Inno's `$q`.

## Follow-ups

- **macOS.** Notify only today. An updater there needs a signed and notarized bundle, a
  replacement strategy for a running `.app`, and the same pinning. Nothing in this change
  targets it.
- The narrow standalone window hides the banner entirely, as it did before, so an update cannot
  be started from that layout.
