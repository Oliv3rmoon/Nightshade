# LZMA SDK 26.06

These are the unmodified C decoder sources and required headers from Igor Pavlov's public-domain LZMA SDK 26.06. The SDK's notice is in [lzma-sdk.txt](lzma-sdk.txt). [SDK home](https://www.7-zip.org/sdk.html)

- [Original SDK archive](https://github.com/ip7z/7zip/releases/download/26.06/lzma2606.7z)
- SHA-256 `1d9da340870b12712e9068be178a4436fbad785486b62aed6e2aa88ea1e3bb65`

The C source list follows `C/Util/7z/makefile.gcc` in that archive. Build it with `Z7_EXTRACT_ONLY` and `Z7_PPMD_SUPPORT`. The Nightshade adapter provides its own memory reader and quota-backed allocator. The SDK sample program, file I/O, allocator, encoders and optional assembler are outside this source set.
