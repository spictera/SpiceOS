# Applications

Application-specific sources live under `apps/<name>/`. Resident OS interfaces
stay in `libraries/`, hardware drivers in `devices/`, and Exec in `exec/`.

`browser/` is the first application: a native LVGL local and HTTP/HTTPS HTML preview using
NetSurf's Hubbub parser. It is currently linked into the Workbench module and
runs on its UI task. The directory boundary does not yet imply an independently
loaded or isolated process. Workbench remains the system desktop in `workbench/`.

Future application modules need a general loader/launcher and an interface to
the desktop's window and event system before they can run independently.
