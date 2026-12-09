# Folder Launcher for Windows 11

![Green folder icon with Fol and der on two lines](assets/FolderLauncher.png)

Open a folder's contents from its own Windows 11 taskbar button. One click shows a compact menu for opening files and browsing subfolders, even with File Explorer closed. Each pin has a folder-shaped icon labeled with the first six characters of the folder name.

It brings the Windows 10 taskbar folder toolbar workflow to Windows 11 for people who used that feature or restored it with ExplorerPatcher.

**[Download FolderLauncher.exe (x64)](https://github.com/sillubox-png/folder-launcher/releases/latest/download/FolderLauncher.exe)** · [Windows 10 22H2 test checklist](#windows-10-22h2-test-checklist)

![A folder menu showing a subfolder, a shortcut, and file icons](assets/menu-preview.png)

## Download and use

1. Download **FolderLauncher.exe** from [GitHub Releases](https://github.com/sillubox-png/folder-launcher/releases/latest) and save it in a permanent location.
2. Run it, choose a folder, and save the folder-named shortcut.
3. Right-click the shortcut in File Explorer and choose **Pin to taskbar**. On Windows 11, check **Show more options** if the command is missing.
4. Repeat for any other folders you want to pin.

Left-click a pin to open its menu. Click a file to open it, or a subfolder to expand it. Use **↑/↓** to select a row, **→** or **Enter** to expand a folder, and **←** or **Esc** to go back. **Esc** on the first menu or an outside click dismisses the menu. Choose **Open this folder in Explorer** to open the current directory in a full Explorer window.

To rename a pin, unpin it, rename its original shortcut, and pin it again. If the target folder moves or is renamed, rerun the launcher to create a shortcut with the new path and icon.

## Compatibility

- **Windows 11 x64** is the intended platform. Separate pins, repeated launches with File Explorer closed, and work-area placement at 125% and 175% scaling were verified on build 26300.10248.
- **Windows 10 22H2 x64** and **Windows 11 on Arm via x64 emulation** are unverified. Compatibility reports are welcome.

### Windows 10 22H2 test checklist

1. Run **winver** and note the edition and full build number.
2. Create two temporary folders, such as **Alpha Test** and **Beta Test**, with a differently named text file in each. Add a nested subfolder to Alpha.
3. Create and pin a launcher shortcut for each. Check that the taskbar shows two separate buttons with distinguishable icons.
4. Close your File Explorer windows. Left-click each pin twice, dismissing the menu between clicks. Check that each opens its own folder every time and that no extra taskbar button appears.
5. Check whether a subfolder opens as a submenu and whether **Esc** and clicking outside dismiss the menus.

Open an issue with your Windows build, whether the two pins stayed separate, and what happened when you clicked them. Screenshots of the test folders are helpful if a step fails.

## How it works

The launcher uses Shell links with distinct AppUserModelIDs and a per-monitor DPI-aware popup. It runs on demand and exits when the menu closes. Directory reads and custom icon lookups run in the background. Windows stock icons appear with the rows, and custom icons load for visible local items. UNC paths and mapped network shares use standard icons.

The menu shows up to 32 rows within the monitor's work area. In a paired test on Windows 11 with icons enabled, the launcher-local redraw change reduced median first-wheel input and repaint from 288 ms to 3 ms. An unavailable folder and a Windows access denial were also tested. Escape dismissed the menu during a stalled UNC read.

## Build and test

Run **build.cmd** with Visual Studio 2022 or Build Tools, **Desktop development with C++**, and a Windows SDK. The result is **release\FolderLauncher.exe**, an unsigned native x64 executable. Run **build.cmd test** to build and execute the smoke test.

The executable also supports `--create-shortcut "C:\path\to\folder" "C:\path\to\Folder Name.lnk"` for creating a shortcut from the command line.

After building the smoke test, run **tests\Check-FolderErrors.ps1** to verify a temporary Windows ACL denial. Pass **-NetworkFolder** with a UNC folder known to stall to check dismissal while a read is pending.

[MIT license](LICENSE)
