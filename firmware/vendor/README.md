# WCH SDK

This directory contains the pinned CH570/CH572 startup code, peripheral headers and drivers, and the matching RF interface and static library used by R10.

- `wch/RF/CH572rf.h` and `libCH57xRF.a`: RF BASIC V1.2 interface and V1.2.0 binary library.
- `sdk_sha256.json`: SHA256 of the 26 unmodified WCH SDK files.

Copyright notices and WCH device-use restrictions remain in the original source headers. The RF library is supplied as a vendor binary; its source is not part of this project. The project-specific linker script is `../linker/P3.ld`.
