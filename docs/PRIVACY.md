# Gantlett Privacy Policy

Last updated: 26 December 2026

Gantlett is a planning app. Your charts are files on your own device, and Gantlett's developer doesn't receive them, or anything else about you or how you use the app. There are no accounts, analytics, advertising, or tracking.

## The assistant

The assistant is optional. You choose who answers it in Settings:

- **Apple Intelligence (on device)**, on Mac and iPad, runs on your device. Your chart and messages don't leave it.
- **Claude (Anthropic API key, or the Claude Code command-line tool in copies of Gantlett downloaded directly)** is provided by Anthropic. To answer, Gantlett sends Anthropic what you type, any picture you attach, and the contents of the chart you're working on (every tab's items, names, dates, notes, resources, and markers), and, if you've attached a codebase, the files the assistant reads from it. It's sent over an encrypted connection, using your own API key or Claude account, and Anthropic handles it under the terms and privacy policy of that key or account (see anthropic.com/legal). Gantlett asks before the first message it sends to Anthropic, and sends nothing until you allow it. You can withdraw that in Settings (Preferences on Linux), where turning off **Allow sending charts to Anthropic** makes it ask again.

Your Anthropic API key is stored in your device's Keychain (on Linux, your desktop's keyring; on Windows, Credential Manager) and sent only to Anthropic.

## GitLab

If you connect a chart to a GitLab project, Gantlett talks directly to the GitLab server you name. It reads the project's issues when you connect or refresh, and sends changes, or new issues made from your tasks, only after you've reviewed and chosen them. Your access token is stored in the Keychain or keyring and sent only to that server. Whoever runs the server handles what it receives. Opening a chart that's connected to a server contacts nothing.

## The MCP server

Gantlett's MCP server is a separate, optional program that lets another AI application, such as Claude Desktop, read and edit your chart files. It runs on your own computer and sends nothing itself, but the application you connect it to receives the contents of the charts it reads, and handles them under its own terms.

## On your device

Gantlett keeps its settings, the list of charts you've opened recently, and any themes you save on your device. It reads pictures you import to find a plan in them on the device, without sending them anywhere. Shortcuts, Siri, and Spotlight can find and edit your charts through the system, on your device.

## Contact

Brendon Humphrey, brendon.humphrey@mac.com
