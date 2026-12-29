The packages are not signed, so macOS and Windows warn about each new download:

- **macOS**: open MetOceanViewer once and dismiss the warning. Then press Open Anyway in System Settings > Privacy & Security, which offers it for about an hour after the first try.
- **Windows**: if SmartScreen shows a warning, press More info, then Run anyway.
- **Linux**: make the AppImage executable: `chmod +x MetOceanViewer-*.AppImage`.

To check a download, compare its SHA-256 with `SHA256SUMS.txt`, or run `gh attestation verify <file> --repo zcobell/MetOceanViewer`.
