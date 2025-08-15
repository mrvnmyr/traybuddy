traybuddy
=========

A tiny GTK3 tray icon application with a right-click context menu that is
defined at runtime by ``$HOME/.config/traybuddy/menu.sh``.

Features
--------
- Uses Meson build system.
- No subdirectories; single-file C program.
- Loads tray icon from ``$HOME/.config/traybuddy/icon.png`` at runtime and
  **watches it for changes**, reloading the icon automatically when it
  changes.
- Left click does nothing.
- Right click opens a menu:
  - Items are read from ``menu.sh -l`` (one item per line), sorted
    alphabetically, followed by a separator (only if there are items) and a
    bottom-most ``Quit``.
- Watches ``menu.sh`` for changes and reinitializes the menu automatically.
- Clicking an item runs ``menu.sh <item>`` (via ``/bin/sh`` if not
  executable). The app still runs if ``menu.sh`` doesn't exist.
- Extra debug logs added to verify icon reloads, menu rebuilds, and action
  execution.

Requirements
------------
- GTK 3 (``gtk+-3.0``), GLib/GIO
- Meson and Ninja
- A system tray / status icon host (e.g. Xfce, LXDE, some GNOME extensions)

Build & Run
-----------
.. code-block:: bash

   meson setup build
   meson compile -C build
   ./build/traybuddy &

Runtime Files
-------------
- Icon: ``$HOME/.config/traybuddy/icon.png`` (hot-reloaded when changed)
- Menu script: ``$HOME/.config/traybuddy/menu.sh``

  *When present*, the program executes ``menu.sh -l`` to list items (one per
  line). Example:

  .. code-block:: bash

     #!/usr/bin/env bash
     if [[ "$1" == "-l" ]]; then
       printf "asd\nbsd\ncsd\n"
       exit 0
     fi
     # Handle menu actions
     case "$1" in
       asd) notify-send "asd clicked" ;;
       bsd) notify-send "bsd clicked" ;;
       csd) notify-send "csd clicked" ;;
     esac

Notes
-----
``GtkStatusIcon`` is deprecated but remains the simplest cross-desktop way
to show a tray icon with GTK 3. Newer approaches (e.g. AppIndicator) are
possible but would add dependencies.
