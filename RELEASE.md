## ODDTAKE for Windows · First open-source preview

ODDTAKE brings project setup, cast, dialogue, art direction, and scene review into one desktop workspace. This preview is for trying that workflow and reporting where it breaks.

- **Download:** ODDTAKE-Setup-0.1.0-rc-win-x64.exe · Windows x64 · 48.0 MiB · per-user installer
- **Status:** Unsigned release candidate. This is not a stable release.
- **Not bundled:** Python, FFmpeg, or model weights. The app includes its worker scripts, not a preconfigured generation environment.
- **Not yet verified:** A complete video render on a fresh Windows PC. Generation requires a compatible Python 3.12 environment and dependencies, FFmpeg, separately configured writing, voice, and motion models, and compatible graphics support.

Uninstall is app-only by default and leaves project, media, and model files in place. The optional shared settings reset also affects other ODDTAKE copies.

**Installer SHA-256**

`925d70e6dd3d534b9fd0bfa757715b5217b6b10a2257cca1c907aa57bd80f598`

In PowerShell, run `Get-FileHash -Algorithm SHA256 -LiteralPath 'ODDTAKE-Setup-0.1.0-rc-win-x64.exe'` from the download folder and compare with the hash above (use the actual filename if it differs). A matching checksum does not replace signed publisher verification.

Original code and software documentation are MIT-licensed. Bundled third-party components remain under their own terms.
