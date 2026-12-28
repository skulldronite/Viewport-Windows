# Performance test load

A test load generator for measuring the Viewport stream. It is **not part of the app**: nothing
builds, ships or installs it.

`load.ps1` covers the screen with a topmost window that animates about 60 times a second
(scrolling small text, a moving gradient and a moving block), so that every run gives the
encoder the same kind of work.

## Run

On the host PC (the one being streamed), from the repository's root:

```powershell
powershell -NoProfile -STA -ExecutionPolicy Bypass -File tools\performance-test\load.ps1 -Seconds 90
```

It closes after the given time (90 seconds if not given), or at once on a click or Esc.

It writes the start time and the update rate it achieved to `load-status.txt` next to the
script. That file is ignored by git.
