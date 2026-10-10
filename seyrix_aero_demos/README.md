# Seyrix Aero — Motion Lab

Open `index.html` in a modern browser. No installation, internet connection, or dependencies are required.

## Included interactions
- Drag the window by its title bar to the left/right edge to snap to 50% of the desktop.
- Dynamic outer-only rounded corners when snapped; borderless floating windows.
- Red traffic light: 300 ms shrink/fade close.
- Yellow traffic light: experimental SVG Genie-inspired minimize into the Dock icon.
- Green traffic light: fullscreen Space-like expansion; click again to restore. The title bar reveals on hover in this compact prototype.
- Dock icon: reopen closed window or restore minimized window.
- Replay Close, Replay Genie, Reset, and a duration slider.

## Engineering notes
This is a **browser visual prototype**, not a native Seyrix compositor implementation. The Genie effect is an approximate SVG path deformation and is not a pixel-perfect warp of the live window texture. For production, use compositor-managed surface warping/mesh deformation, continuous corner masks, animation cancellation, accessibility reduced-motion handling, and dedicated Spaces with actual workspace switching. This prototype shows only one app/window; it does not implement a real window server or multitasking.

## Design targets
- Close: 300 ms
- Open: 350 ms
- Snap: 350 ms
- Fullscreen: 450 ms
- Genie: 390 ms default, adjustable in demo
