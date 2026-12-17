# ODDTAKE

**A local AI filmmaking studio.** Start with a premise, shape the script and cast, and review shots in one desktop workspace.

[Download the Windows preview](https://github.com/AtoHidan/ODDTAKE/releases/tag/v0.1.0-rc) · [Build from source](docs/BUILDING.md) · [Report a problem](https://github.com/AtoHidan/ODDTAKE/issues)

![ODDTAKE's Production workspace](assets/oddtake-preview.png)

![ODDTAKE workflow: Describe, Script, Plan, and Scene Previews](assets/oddtake-workflow.gif)

## What you can try

- Start a project and organize its cast and dialogue.
- Explore built-in art directions and configure production settings.
- Prepare and review scenes when the required local tools are configured.

## Windows preview

**`v0.1.0-rc` is an unsigned Windows x64 release candidate.** It's for evaluating the workspace, not a turnkey video generator. A complete prompt-to-video render on a fresh Windows PC has not been verified.

Setup is per-user. It includes the desktop app, native scene helper, Python worker scripts, and a Vulkan renderer. It does **not** install Python, FFmpeg, or model weights. Production needs Python 3.12 and its worker packages, FFmpeg, configured local writing and voice providers, motion-model files, and a compatible Vulkan driver.

Setup does not migrate existing projects or model setups. Default uninstall removes the app, not projects, media, or model files. The optional shared settings reset can affect other ODDTAKE copies.

The release page has the SHA-256 checksum. It confirms file integrity; it does not identify a publisher.

## Feedback

If something breaks, tell us what you clicked, what you expected, and what happened. Include your Windows version, GPU, and whether you were opening the app or trying to render. Keep private projects, credentials, and personal paths out of public reports.

## License

Original ODDTAKE source and documentation are [MIT-licensed](LICENSE). [Third-party components, artwork and branding](NOTICE.md) are separate.
