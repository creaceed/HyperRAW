# Local native dependency packages

This directory provides stable build paths for machine-local dependency
packages. The symlinks are ignored by Git.

From the repository's `Android/` directory, create:

```shell
ln -s /absolute/path/to/jxl/output hyperraw/native-deps/jxl
ln -s /absolute/path/to/dng-sdk/output hyperraw/native-deps/dng-sdk
```

Expected JXL package layout:

```text
jxl/
├── cmake/JxlAndroidConfig.cmake
├── include/
└── lib/<abi>/libjxl_all.a
```

Expected DNG SDK package layout:

```text
dng-sdk/
├── cmake/DngAndroidConfig.cmake
├── include/
└── lib/<abi>/
    ├── libdng.a
    ├── libdng_jpeg.a
    └── libdng_z.a
```

Both packages must provide release, PIC static archives for `arm64-v8a`,
`armeabi-v7a`, and `x86_64`, built for API 23 with NDK
`30.0.16248370` and `c++_static`.
