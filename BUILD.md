# Building GOBTENHANCED 0.1.0-rc8

Use PSPDEV with PSPSDK and GNU Make. Run the following in a disposable copy of this source directory with PSPDEV's bin directory on PATH.

```sh
make clean
make
sha256sum gobt.prx
```

The build produces `gobt.prx`. Firmware images, extraction tools and extra CFW libraries are unnecessary. The same binary works in both installation folders. Keep a single configuration on internal storage. See the installation guide for the load lists.

Run `python3 tests/check_fingerprints.py` with a native C99 compiler available as `cc` for the portable checks. They use synthetic inputs and Python's SHA-256 implementation. The full private regression suite also exercises device captures and modeled callbacks.

## Firmware checks

The plugin verifies the live PSP modules before using firmware-specific addresses. It accepts unchanged instructions and specific MIPS relocations. Byte-sized hints help select possible original words. Only a matching SHA-256 digest for every required block passes the fingerprint check. Pointer, export, size, patch ownership and platform checks apply separately.

`src/fingerprints.inc` is a checked-in build input. The optional generator under `tools` documents how it was produced from three privately held inputs. It outputs fingerprints and verification metadata. Running it is unnecessary when building from this tree. Keep firmware and runtime records private.

The RC8 PSPDEV build used GCC 15.2.0. Other toolchain versions may produce different bytes. The tested plugin retains the RC7 diagnostic label. The RC8 `gobt.prx` SHA-256 is `88b3bdb02ea1f63ba25797101609d513c707a3dc3a9c3fc391838f2ef51832cd`.
