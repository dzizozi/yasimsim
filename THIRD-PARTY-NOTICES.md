# Third-party notices

YaSimsim is MIT-licensed (see `LICENSE`). It ships or uses these third-party components:

| Component | Use | Licence | Source |
|---|---|---|---|
| Microsoft WebView2 SDK (WebView2LoaderStatic.lib, headers) | Windows window | BSD-style licence by Microsoft Corporation (`third_party/webview2/LICENSE.txt`) | https://www.nuget.org/packages/Microsoft.Web.WebView2 |
| IBM Plex Sans Arabic | Arabic text | SIL Open Font License 1.1 (`app/ui/fonts/OFL-fonts.txt`) | https://github.com/IBM/plex |
| Inter | Latin text | SIL Open Font License 1.1 | https://github.com/rsms/inter |
| qrcode-generator (app/ui/qrcode.js) | Apple Watch QR code | MIT, Copyright (c) 2009 Kazuhiko Arase | https://github.com/kazuhikoarase/qrcode-generator |
| JetBrains Mono | addresses and IDs | SIL Open Font License 1.1 | https://github.com/JetBrains/JetBrainsMono |

The interface icons are drawn for YaSimsim (MIT). The design of the sidebar is inspired by the
"Glassy Sidebar" concept shared by Arastoo on Instagram; no code or asset from it is included.

## Trademarks
Apple, Apple Watch, Touch ID, macOS, iPhone and Shortcuts are trademarks of Apple Inc.
Microsoft, Windows, Windows Hello and WebView2 are trademarks of Microsoft Corporation.
RustDesk, AnyDesk and Tailscale are trademarks of their respective owners.
YaSimsim is an independent open-source project, not affiliated with, endorsed or sponsored by any of them.

## Security disclaimer
YaSimsim stores your Windows password encrypted in the Windows LSA secret store and unlocks the
computer when a paired device asks. Use it only on computers you own or are allowed to manage.
The software is provided "as is", without warranty (see `LICENSE`).
