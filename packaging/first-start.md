The packages are not signed, so macOS and Windows warn about each new download:

- **macOS** blocks the first start. Open MetOceanViewer once and dismiss the warning, then: System Settings › Privacy & Security › Open Anyway, which is there for about an hour after the first try.
- **Windows**: if SmartScreen stops the installer, press More info, then Run anyway. The installer needs no administrator.
- **Linux**: make the AppImage executable: `chmod +x MetOceanViewer-*.AppImage`.

To check a download, compare its SHA-256 with `SHA256SUMS.txt`, or run `gh attestation verify <file> --repo zcobell/MetOceanViewer`.
