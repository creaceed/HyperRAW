# Vendor Binaries

This directory is intentionally tracked but does not contain the actual third-party binary artifacts.

Before building this package, provide local symlinks for the required XCFrameworks:

- `Vendor/libdng.xcframework`
- `Vendor/libjxl.xcframework`

See the main README.md for supported versions.

Example:

```sh
ln -s /path/to/libdng.xcframework Vendor/libdng.xcframework
ln -s /path/to/libjxl.xcframework Vendor/libjxl.xcframework
```

The symlink targets are user-managed and are not committed to this repository.
