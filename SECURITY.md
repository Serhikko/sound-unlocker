# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in SoundUnlocker — including issues in the DSP/VST2 plugin, Equalizer APO integration, UAC setup helper, or release artifacts — please **do not** open a public GitHub issue.

Instead, report it privately using GitHub's Private Vulnerability Reporting:

- https://github.com/Serhikko/sound-unlocker/security/advisories/new

Please include a clear description of the issue, steps to reproduce, and affected version/commit. Reports are acknowledged as soon as possible and fixes are coordinated before public disclosure.

## Verifying Official Releases

Official Windows releases (`v1.0.1` and later) are built directly by GitHub Actions from tagged commits and published alongside `SHA256SUMS.txt` and a signed GitHub build provenance attestation:

```powershell
Get-FileHash .\SoundUnlocker-win64.zip -Algorithm SHA256
gh attestation verify .\SoundUnlocker-win64.zip -R Serhikko/sound-unlocker
```
