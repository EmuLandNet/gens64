librashader 0.12.1 (https://github.com/SnowflakePowered/librashader, tag librashader-v0.12.1), the C headers
only: gens-fltk loads librashader.so / librashader.dll at run time (librashader_ld.h) and is built without
Rust. MPL-2.0 (LICENSE.md). librashader_ld.h is changed: on Linux the library is looked for beside the
program first (gens64_librashader_dlopen).

The library: Linux, for glibc 2.30 (zig, cargo-zigbuild), OpenGL runtime only:
  cargo zigbuild -j 2 -p librashader-capi --profile optimized --no-default-features \
    --features runtime-opengl --target x86_64-unknown-linux-gnu.2.30
  -> target/x86_64-unknown-linux-gnu.2.30/optimized/liblibrashader_capi.so, renamed librashader.so
Windows: librashader.dll of the GitHub release (librashader-x86_64-windows).

zig 0.17 runs out of memory optimizing glslang-sys' native/glslang/SPIRV/doc.cpp: before building, add
`#pragma clang optimize off` at its top (in ~/.cargo/registry/src/*/glslang-sys-0.8.1*/).
