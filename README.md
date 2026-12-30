<p align="center">
  <img src="assets/spiceos-logo.jpg" alt="SpiceOS Logo" width="220" />
</p>
# History
The Soul in the Silicon: The Story of SpiceOS

In 1985, a group of renegade engineers changed computing forever. 

While the rest of the industry was building beige, soulless business machines, they built the Amiga—a computer powered by a custom chipset with a beating heart. They didn't give their chips cold serial numbers; they named them Agnus, Denise, and Paula, after the women who inspired them.

Decades later, computing grew heavy, bloated, and insecure. Operating systems became monolithic fortresses patched together with duct tape. It was time to return to the spirit of efficiency, speed, and personality—built on the open freedom of RISC-V and the unbreakable capability-based security of CHERI.

It was time to add a little Spice.

At the core of SpiceOS beats a modern microkernel trinity, carrying forward the Amiga tradition by honoring the family that made it possible:

• CHARLITA (The Executive & Arbiter): Named after the steady heart of the home, Charlita is where the crucial decisions are made. Serving as the microkernel's scheduler, capability manager, and system arbiter, she ensures that every process plays by the rules, keeping the system balanced, secure, and effortlessly responsive.

• DESIRÉE (The Artist & Compositor): Inspired by a daughter who always strives to make the world as beautiful as possible—and echoing the legendary Denise chip—Desirée rules the pixels. She is the hardware-accelerated graphics compositor and display engine, rendering crisp typography, fluid animations, and a desktop environment that is a joy to behold.

• ANNICA (The Scholar & Sensory Engine): Named after the sharp, brilliant mind that always knows how to make sense of complex information—and paying homage to Paula—Annica handles data streams, audio, I/O, and system telemetry. Whether routing crystal-clear sound or inspecting deep system diagnostics, Annica sees and understands everything flowing through the machine.

Powered by SpiceFS and commanded through SpiceShell, SpiceOS proves that an operating system doesn't have to choose between bleeding-edge memory safety and joyful, lightweight speed.
Fast. Secure. Full of flavor.

# SpiceOS
The name is something that comes from the invitors company: Spictera.

## Boot screen
Spark the kickstart screen

![Spark a kickstarter](assets/screenshots/spark-kickstart.jpg)

## Workbench desktop

![SpiceOS Workbench with the Desirée file browser open on SYS:, desktop icons on the left, and the launcher dock along the bottom](assets/screenshots/spiceos-workbench.png)

## SpiceShell

Open [SpiceShell](libraries/dos_library.md) from Workbench to browse files,
run programs and scripts, manage permissions, and install packages.

## Toolbar

A small quick-launch toolbar (dock) sits along the bottom of the screen. It
starts with Files, Notes, Preferences, SpiceShell and SpiceNet.

![Workbench dock, smaller icons and toolbar, hover highlight and a dragged tile](assets/screenshots/workbench-dock-before-after.png)

**Hover highlight.** Moving the pointer over a tile highlights it (light blue
background and border) so you can see which program you are about to click.

![Hover highlight on one tile](assets/screenshots/workbench-dock-zoom.png)

**Add an icon or program.** Hold the left mouse button on a desktop icon or a
file in a file window, drag it onto the toolbar and release. A ghost follows
the pointer and turns green over the toolbar; on release the item becomes a new
tile. Duplicates are skipped, and the tiles shrink so the dock still fits
(`DockRelayout`).

![Dragging a desktop icon to the toolbar](assets/screenshots/workbench-dock-drag.png)

![The dropped tile added to the toolbar](assets/screenshots/workbench-dock-dropped.png)

**Remove a tile.** Right-click a tile to open a small menu with **Open** and
**Remove from toolbar**. Removing deletes the tile and the remaining tiles grow
back. Right-click elsewhere on the desktop opens the normal desktop menu.

![Dock gesture diagram: hover, drag, drop, right-click menu and remove](assets/screenshots/workbench-dock-diagram.svg)

The dock is session-scoped: it is rebuilt from the fixed list at boot, so
tiles added or removed with drag and right-click last until the next reboot.
The implementation lives in `workbench/src/lvgl_desktop.c` (`DockTile`,
`DockRelayout`, `DockHoverTick`, `DockShowMenu`, `DockAddTile`, `DockAddFile`,
`DesktopDragPoll`) and `workbench/src/icon_drag.inc` (`DropDestination`,
`FinishDrag`).

## Info / Icon
The Window manager is similar to classic Amiga, where one can add an .info file with the graphical representation of the file object.
This file also is used to remember the icons position inside the window / folder.

## Drag and drop
One can drag, and drop files and folders to new position, or to new path / location on the filesystem.
Holding down left mouse button on an icon selects the icon, moving the mouse while holding down the left mouse button moves the icon.
Holding down left mouse button outside any icon will start an animated box, so that one can select multiple objects.

## Menus
Right menu opens menu

## Double click
Double click on left mouse button executes/starts a program or enters a directory, or loads the selected file into the associated program (mimetype mpg launches videoplayer for example)

## ANNICA
ANNICA is the operating system device layer.
- input.device : handling keyboard, mouse
- audio.device : handling speakers, microphone
- virtio.block : handling virtual block device
- narative.device :  handling of text to voice

### SpiceFS
The filesystem SpiceFS is a capability based filesystem. In a classic POSIX based filesystem, a program that is started by a user inherits same permission rights as the user. This is a bad design, so we enriched this so that a program that is started by a user instead has "no rights; as a start". The program has to ask the user for permissions to read / write files and folders, or execute other programs. This permission will be stored on the filesystem or directories so that it remember the consents for next usage.
It also remember the revocations as well as the grants.
If one wants to investigate this later, to change these grants/revokes, than that is ofcourse possible too.
The persmissions, rights, grants and revokes is hart of this operating system. We call this CHARLITA, the one who decides.

## CHARLITA
This is the hart of the operating system. Everything is a capability. The capability can be shared, granted, revoked, or reassigned.
This includes also the filesystem SpiceFS, as well as the MEMORY inside the system.
A program that is trying to access outside the capability memory protected area will fire a trap exception.
A program that is trying to access a file will fire a `NOTIFICATION` to the user for a grant/revoke consenting decision.

## DESIRÉE
The graphical interface is based on LVGL; a liteweight graphical interface that is responsive and fast.

## LIBRARIES
SpiceOS uses Amiga libraries with a name server in the kernel.
- exec.library : handles core OS functionalities, such as AddTask, AllocMem, PutMsg, OpenLibrary etc
- dos.library  : handles disk oriented operations, such OpenFile, ReadFile, WriteFile etc

These libraries gets loaded into memory when the first program has a need for it.
A program that wants to open a library gets a capability entry pointer to where it is located in memory, and can only access the entry points of the functions described in the library.
A counter inside the library will represents how many programs that are currently using it.
When the counter is 0 the library is offloaded from memory.

[![Sponsor SpiceOS](https://img.shields.io/badge/Sponsor-SpiceOS-ea4aaa?style=for-the-badge&logo=githubsponsors)](https://github.com/sponsors/spictera)

![Architecture](https://img.shields.io/badge/Architecture-CHERI--RISC--V-blue)
![License](https://img.shields.io/badge/License-Apache%202.0-green)
![Security](https://img.shields.io/badge/Security-Pure%20Capability-purple)
![Status](https://img.shields.io/badge/Status-Active%20Development-orange)
