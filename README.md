# Folder Launcher for Windows 11

![Green folder icon with Fol and der on two lines](assets/FolderLauncher.png)

Pin your most-used folders to the Windows 11 taskbar. One click opens a compact menu of their files and subfolders, even with File Explorer windows closed. Keep templates, work files, and shortcuts within reach and off the desktop.

**[Download the Windows 11 installer (x64)](https://github.com/sillubox-png/folder-launcher/releases/latest/download/FolderLauncher-Setup.exe)** · [Standalone executable (x64)](https://github.com/sillubox-png/folder-launcher/releases/latest/download/FolderLauncher.exe)

**[Watch the 30-second demo](https://sillubox-png.github.io/folder-launcher/demo.html)** · [Download MP4](https://raw.githubusercontent.com/sillubox-png/folder-launcher/main/assets/FolderLauncher_demo.mp4)

Scroll through System32, see the right-click menu, and open a project file directly from the taskbar.

[![Folder menu with Open this folder in Explorer in bold above a subfolder, a shortcut, and files](assets/menu-preview.png)](https://sillubox-png.github.io/folder-launcher/demo.html)

- **One button per folder.** Each pin has a folder icon labeled with up to six characters of the folder name.
- **Fast access.** In a warm benchmark on one Windows 11 PC, Folder Launcher displayed the same local folders in 70–83 ms versus 266–276 ms for a new File Explorer window.
- **Runs on demand.** There is no launcher process between uses, startup task at sign-in, or background service.
- **Works alongside Explorer.** It runs in its own process and uses documented Windows APIs. It leaves Explorer and the taskbar's pin storage alone, reducing dependence on internals that can change with Windows updates.

It brings the Windows 10 folder toolbar workflow to Windows 11.

## Download and use

1. Run **FolderLauncher-Setup.exe** to install for your Windows account. The installer needs no administrator access. If you prefer the standalone executable, save **FolderLauncher.exe** in a permanent location.
2. Open **Folder Launcher** from Start or run the standalone executable. Choose a folder and save the shortcut. The Save dialog opens in `%LOCALAPPDATA%\FolderLauncher` by default.
3. Right-click the shortcut in File Explorer and choose **Pin to taskbar**. On Windows 11, check **Show more options** if the command is missing.
4. Repeat for any other folders you want to pin.

Left-click a pin to open its menu. Click a file to open it, or a subfolder to expand it. Use **↑/↓** to select a row, **→** or **Enter** to expand a folder, and **←** or **Esc** to go back. **Esc** on the first menu or an outside click dismisses the menu. Choose **Open this folder in Explorer** to open the current directory in a full Explorer window.

Type the start of a file or folder name to select it in the current menu. **Backspace** removes a character. After a one-second pause, the next key starts a fresh search.

Right-click a file or folder for **Copy**, **Copy full path**, **Show in File Explorer**, or **Properties**. For files, **Open with…** lists registered apps and lets you browse for another executable. Use **Copy** to paste the item in File Explorer or **Copy full path** to paste its location as text. Press **Esc** or click the folder list outside the right-click menu to close it. The next click in the list works normally.

To rename a pin, unpin it, rename its original shortcut, and pin it again. If the target folder moves or is renamed, rerun the launcher to create a shortcut with the new path and icon.

### Updates and existing pins

The installer puts the executable in `%LOCALAPPDATA%\Programs\FolderLauncher`. Run a newer installer to replace it at the same path. Pins already pointing there keep their folder targets, icons and positions. The shortcut and executable can be available at sign-in while an encrypted target drive is still locked.

If existing pins point to a standalone copy elsewhere, create shortcuts from the installed copy and pin them once to switch to the installed path. Alternatively, keep the standalone copy in place and replace its executable manually.

To uninstall, unpin your folder buttons and remove **Folder Launcher** from **Settings → Apps → Installed apps**. Your saved shortcuts and icons remain in `%LOCALAPPDATA%\FolderLauncher`.

## Compatibility

- **Windows 11 x64** is the intended platform. Separate pins, repeated launches with File Explorer closed, and work-area placement at 125% and 175% scaling were verified on build 26300.10248.
- **Windows 11 on Arm via x64 emulation** is unverified.

## How it works

The launcher uses Shell links with distinct AppUserModelIDs and a per-monitor DPI-aware popup. Directory reads and custom icon lookups run in the background while the menu is open. Windows stock icons appear with the rows, and custom icons load for visible local items. UNC paths and mapped network shares use standard icons.

The menu shows up to 32 rows within the monitor's work area. An unavailable folder and a Windows access denial were tested, and Escape dismissed the menu during a stalled UNC read.

The opening-time benchmark used 128-item and 2,048-item folders on Windows 11 build 26300.10251. Each result is the median of seven warm runs from shortcut activation to a populated, drawn view. File Explorer reused its existing Windows shell process.

## Build and test

Run **build.cmd** with Visual Studio 2022 or Build Tools, **Desktop development with C++**, and a Windows SDK. The result is **release\FolderLauncher.exe**, an unsigned native x64 executable. Run **build.cmd test** to build and execute the smoke test.

To build the per-user installer, compile the executable first, then run `ISCC.exe /DAppVersion=0.2.1 installer\FolderLauncher.iss` with Inno Setup 6. The result is **release\FolderLauncher-Setup.exe**. Use the intended version in place of `0.2.1` for later releases.

The executable also supports `--create-shortcut "C:\path\to\folder" "C:\path\to\Folder Name.lnk"` for creating a shortcut from the command line.

After building the smoke test, run **tests\Check-FolderErrors.ps1** to verify a temporary Windows ACL denial. Pass **-NetworkFolder** with a UNC folder known to stall to check dismissal while a read is pending.

[MIT license](LICENSE)
