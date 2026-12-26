# steam-vr-wayland-cursor-fix

Small `LD_PRELOAD` workaround for SteamVR / Steam Link Desktop View on Wayland (tested on KDE Plasma 6.8 Wayland + Steam Link on Quest 2).

## What's broken

When running Steam with `-pipewire` on Wayland, Desktop View streams fine, and clicks actually go through (`steamui.so` uses `XTestFakeButtonEvent`), but moving the VR laser doesn't move the real desktop cursor:

1. `CVR2DGameOverlay::CDesktopSimulateMouseThread` (`steamrt64/steamui.so`) moves the cursor via `SDL_WarpMouseGlobal` (`SDL3_0.0.0`), which ends up calling `XWarpPointer`. XWayland ignores `XWarpPointer`, so the real cursor stays put and clicks land wherever the physical mouse last was.
2. Even after routing `SDL_WarpMouseGlobal` to `XTestFakeMotionEvent`, Steam polls `SDL_GetGlobalMouseState` (`XQueryPointer`) to detect if you moved your physical mouse. Over native Wayland windows, `XQueryPointer` returns stale coordinates, which makes Steam think the physical mouse moved (`m_bPhysicalMouseActive = 1`) and stop warping the pointer on hover (only teleporting when you click).

## What this does

Intercepts `SDL_WarpMouseGlobal@@SDL3_0.0.0` and `SDL_GetGlobalMouseState@@SDL3_0.0.0` inside the `steam` process when `WAYLAND_DISPLAY` is set:

- Sends pointer motion via `XTestFakeMotionEvent` (which XWayland forwards through `libei`, same path Steam already uses for clicks).
- Returns the last warped position from `SDL_GetGlobalMouseState` while VR warping is active, until the real pointer actually changes position away from the warped spot (physical mouse movement).

Only activates for the `steam` binary itself, so child processes/games aren't affected.

## Build & use

No X11/SDL dev headers needed, everything is `dlopen`'d at runtime.

```sh
make
make install
```

Then start Steam with:

```sh
LD_PRELOAD="$HOME/.local/lib/steam_vr_warp_fix.so" steam -pipewire
```

If you want it persistent, update the `Exec=` line in `~/.local/share/applications/steam.desktop` (copy it from `/usr/share/applications/steam.desktop` first if you don't have one).

Make sure your Wayland compositor allows XWayland remote control / EIS input (on KDE Plasma, allow it when the portal prompt appears or enable it in System Settings -> Application Permissions -> Legacy X11 App Support).
