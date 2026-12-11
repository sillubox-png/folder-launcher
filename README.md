# Folder Launcher for Windows 11

![Green folder icon with Fol and der on two lines](assets/FolderLauncher.png)

Open a folder's contents from its own Windows 11 taskbar button. One click shows a compact menu for opening files and browsing subfolders, even with File Explorer closed. Each pin has a folder-shaped icon labeled with the first six characters of the folder name.

It brings the Windows 10 taskbar folder toolbar workflow to Windows 11 for people who used that feature or restored it with ExplorerPatcher.

**[Download the Windows 11 installer (x64)](https://github.com/sillubox-png/folder-launcher/releases/latest/download/FolderLauncher-Setup.exe)** · [Standalone executable (x64)](https://github.com/sillubox-png/folder-launcher/releases/latest/download/FolderLauncher.exe)

![A folder menu showing a subfolder, a shortcut, and file icons](assets/menu-preview.png)

## Download and use

1. Run **FolderLauncher-Setup.exe** to install for your Windows account. The installer needs no administrator access. If you prefer the standalone executable, save **FolderLauncher.exe** in a permanent location.
2. Open **Folder Launcher** from Start or run the standalone executable. Choose a folder and save the shortcut. The Save dialog opens in `%LOCALAPPDATA%\FolderLauncher` by default.
3. Right-click the shortcut in File Explorer and choose **Pin to taskbar**. On Windows 11, check **Show more options** if the command is missing.
4. Repeat for any other folders you want to pin.

Left-click a pin to open its menu. Click a file to open it, or a subfolder to expand it. Use **↑/↓** to select a row, **→** or **Enter** to expand a folder, and **←** or **Esc** to go back. **Esc** on the first menu or an outside click dismisses the menu. Choose **Open this folder in Explorer** to open the current directory in a full Explorer window.

To rename a pin, unpin it, rename its original shortcut, and pin it again. If the target folder moves or is renamed, rerun the launcher to create a shortcut with the new path and icon.

### Updates and existing pins

The installer puts the executable in `%LOCALAPPDATA%\Programs\FolderLauncher`. Run a newer installer to replace it at the same path. Pins already pointing there keep their folder targets, icons and positions. The shortcut and executable can be available at sign-in while an encrypted target drive is still locked.

If existing pins point to a standalone copy elsewhere, create shortcuts from the installed copy and pin them once to switch to the installed path. Alternatively, keep the standalone copy in place and replace its executable manually.

To uninstall, unpin your folder buttons and remove **Folder Launcher** from **Settings → Apps → Installed apps**. Your saved shortcuts and icons remain in `%LOCALAPPDATA%\FolderLauncher`.

## Compatibility

- **Windows 11 x64** is the intended platform. Separate pins, repeated launches with File Explorer closed, and work-area placement at 125% and 175% scaling were verified on build 26300.10248.
- **Windows 11 on Arm via x64 emulation** is unverified.

## How it works

The launcher uses Shell links with distinct AppUserModelIDs and a per-monitor DPI-aware popup. It runs on demand and exits when the menu closes. Directory reads and custom icon lookups run in the background. Windows stock icons appear with the rows, and custom icons load for visible local items. UNC paths and mapped network shares use standard icons.

The menu shows up to 32 rows within the monitor's work area. In a paired test on Windows 11 with icons enabled, the launcher-local redraw change reduced median first-wheel input and repaint from 288 ms to 3 ms. An unavailable folder and a Windows access denial were also tested. Escape dismissed the menu during a stalled UNC read.

## Build and test

Run **build.cmd** with Visual Studio 2022 or Build Tools, **Desktop development with C++**, and a Windows SDK. The result is **release\FolderLauncher.exe**, an unsigned native x64 executable. Run **build.cmd test** to build and execute the smoke test.

To build the per-user installer, compile the executable first, then run `ISCC.exe /DAppVersion=0.2.0 installer\FolderLauncher.iss` with Inno Setup 6. The result is **release\FolderLauncher-Setup.exe**. Use the intended version in place of `0.2.0` for later releases.

The executable also supports `--create-shortcut "C:\path\to\folder" "C:\path\to\Folder Name.lnk"` for creating a shortcut from the command line.

After building the smoke test, run **tests\Check-FolderErrors.ps1** to verify a temporary Windows ACL denial. Pass **-NetworkFolder** with a UNC folder known to stall to check dismissal while a read is pending.

[MIT license](LICENSE)
