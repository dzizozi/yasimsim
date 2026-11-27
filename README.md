<p align="center"><img src="app/icons/128x128.png" width="96" alt="YaSimsim"></p>
<h1 align="center">YaSimsim</h1>
<p align="center"><b>Open sesame for your Windows PC.</b><br>Unlock it from your Mac with Touch ID, or with the Action button of your Apple Watch.</p>
<p align="center"><a href="README.ar.md">العربية</a> · <a href="README.fr.md">Français</a> · <b>English</b></p>

> **Beta 0.1.0.** The first public test version. It works on the author's PC, but the Mac pairing and the new Apple Watch setup are still being tested. Keep your PIN or password at hand, and report problems in [Issues](https://github.com/dzizozi/yasimsim/issues).

<p align="center"><img src="docs/images/en-status.png" width="600" alt="YaSimsim on Windows"></p>

## What it does

| You are… | You do… | The PC… |
|---|---|---|
| on your **Mac**, looking at the locked PC in **RustDesk** or **AnyDesk** | put your finger on **Touch ID** | unlocks |
| near the PC with your **Apple Watch** | press the **Action button** | unlocks |

- Your fingerprint never leaves your Mac. Only an unlock request travels, carrying a secret that belongs to that Mac alone.
- Your Windows password is kept **encrypted on the PC** (Windows LSA store). It never travels over the network.
- The PC only listens on your **local network** and **Tailscale**, never on the open Internet.

## What you need

- **Windows 10 or 11** with a password account (a local account or a Microsoft account; the PIN alone is not enough).
- For Touch ID: a **Mac with Touch ID** (macOS 13 or newer) and **RustDesk** or **AnyDesk**.
- For the watch: an **Apple Watch Ultra** (Action button) paired with an **iPhone**.
- Both devices on the **same network**, or both on **[Tailscale](https://tailscale.com)** (free) to unlock from anywhere.

## 1. Install on Windows (5 minutes)

1. Download **`YaSimsim-Windows-0.1.0-beta.zip`** from [Releases](https://github.com/dzizozi/yasimsim/releases) and unzip it.
2. Double-click **`Install.cmd`**, then click **Yes** in the Windows prompt.
   *Windows may say "Windows protected your PC" because the app is not signed by a paid certificate: click **More info → Run anyway**.*
3. Type your **Windows password** twice (the password, not the PIN). Nothing is shown while you type. Windows checks it before saving it.
4. When you see **`INSTALL-OK`**, YaSimsim opens. The Status page must be green:

<p align="center"><img src="docs/images/en-status.png" width="520"></p>

> If you change your Windows password later, run `Install.cmd` again and type the new one.

## 2. Apple Watch (3 minutes)

1. In YaSimsim on the PC: **Apple Watch → Show QR code**. Your iPhone must be on the **same Wi-Fi** as the PC.
2. Scan the code with the **iPhone camera** and open the page.
3. On the page:
   - **Install the shortcut**, then **Add Shortcut**. If the Files app opens, tap the file.
   - **Activate**, then **Open**, then **Allow** for Reminders. Your PC code is kept in a reminder named **YaSimsim** that the watch reads. Do not delete it.
4. On the watch: **Settings → Action Button → Shortcut → YaSimsim**.
5. Lock the PC (**Win + L**) and press the Action button.

<p align="center"><img src="docs/images/en-watch.png" width="520"></p>

## 3. Mac with Touch ID (3 minutes)

1. Download **`YaSimsim-Mac-0.1.0-beta.zip`** from [Releases](https://github.com/dzizozi/yasimsim/releases) and unzip it.
2. Right-click **`Install YaSimsim.command`** → **Open** → **Open**. (A plain double-click is blocked the first time because the app is not notarized by Apple.)
   A **lock icon** appears in the menu bar. YaSimsim now starts with your Mac.
3. On the Mac, connect to your PC with **RustDesk** (or AnyDesk). The Mac notices that the PC runs YaSimsim and asks for a **pairing code**.
4. In the RustDesk window, open YaSimsim on the PC: **Pair a device → Show the code**. Type the 6 digits on the Mac. The code works for 5 minutes, once.

<p align="center"><img src="docs/images/en-pair.png" width="520"></p>

5. Done. From now on, whenever RustDesk shows that PC **locked**, your Mac asks for **Touch ID** and the PC unlocks.

> The Mac did not ask for the code? Use the menu bar icon → **Pair a PC by address…** and type the PC address shown on its Status page.

## 4. Manage your devices

**Paired devices** lists everything that can unlock the PC, with the last unlock time. Use the switch to pause a device, or the bin to remove it.

<p align="center"><img src="docs/images/en-devices.png" width="520"></p>

**General** has the language (Arabic, French, English), updates and the legal information. YaSimsim looks for a new version **every time it opens** and only suggests it. It never installs anything by itself.

<p align="center"><img src="docs/images/en-general.png" width="520"></p>

## Problems?

| What you see | What to do |
|---|---|
| Status is orange: *Service stopped* | Restart the PC, or run `Install.cmd` again. |
| The watch says *invalid URL* or nothing happens | Tap **Activate** on the setup page again, and check that the **YaSimsim** reminder exists. |
| The watch says *Wrong code* | The PC secret changed: scan a new QR code and tap **Activate**. |
| *Blocked for 10 minutes* | 5 wrong attempts were made. Wait 10 minutes. |
| The PC does not unlock and shows *the saved password was not accepted* | You changed the Windows password: run `Install.cmd` again. |
| The Mac never asks for Touch ID | The PC must be **locked** and RustDesk must be the window **in front**. Check the menu bar icon: the PC must be listed. |

The PIN or password still works on the lock screen. YaSimsim only adds an option to it.

## Uninstall

- **Windows:** double-click `Uninstall.cmd` (it removes the sign-in option first, then the service and the stored password).
- **Mac:** right-click `Uninstall YaSimsim.command` → **Open**.
- **iPhone:** delete the **YaSimsim** shortcut and the **YaSimsim** reminder.

## Security, in short

- Each Mac gets its **own secret** when it is paired. Remove a device and only that device stops working.
- The pairing code has 6 digits, works **once** for **5 minutes**, and 5 wrong tries block the PC for 10 minutes.
- The QR code is valid for **10 minutes**. Only the YaSimsim app installed in *Program Files* can create it.
- The watch shortcut holds a secret link: anyone who copies the **YaSimsim** reminder could unlock the PC from your network. Keep your iPhone locked, and switch the watch off in **Paired devices** if your phone is lost.
- Use YaSimsim only on computers you own or are allowed to manage.

## Build from source

- **Windows:** Visual Studio 2022 Build Tools (C++). Run `windows\build.cmd` (service and sign-in DLL) and `windows\build_app.cmd` (the window).
- **Mac:** Xcode command-line tools. Run `mac/build_app.sh`.
- **Watch shortcut:** `shortcut/make_shortcut.py`, then sign it on a Mac with `shortcuts sign --mode anyone`.

## Licence and credits

Free and open source under the [MIT licence](LICENSE). © 2026 **Azzeddine EL KHALDI**, design and development.
Third-party components and trademarks: see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). YaSimsim is an independent project, not affiliated with Apple, Microsoft, RustDesk, AnyDesk or Tailscale.
