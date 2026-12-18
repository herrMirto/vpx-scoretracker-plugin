# Viewer interface

The single TypeScript/Vite interface embedded in the native C++ Viewer. It displays
local game history and read-only machine high scores. Folder selection, settings,
confirmed deletion and logs are provided by the Viewer's C++ backend through its
loopback API; the page has no filesystem access of its own.
There is no uploader, signing interface, plugin installer or automatic updater.

```sh
npm ci
npm run check
npm test
npm run build
```

`npm run build` writes `dist/index.html`, which CMake embeds in the Viewer.
`npm test` also drives the real executable's API when `SCORETRACKER_VIEWER`
points to it. `npm run dev` runs the native API next to Vite hot reload.
See [Viewer development and packaging](../viewer/README.md).
