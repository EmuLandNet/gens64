librashader 0.12.1 (https://github.com/SnowflakePowered/librashader, tag librashader-v0.12.1), the C headers
only: gens-fltk loads librashader.so / librashader.dll at run time (librashader_ld.h) and is built without
Rust. MPL-2.0 (LICENSE.md). librashader_ld.h is changed: on Linux the library is looked for beside the
program first (gens64_librashader_dlopen).

The library: Linux, for glibc 2.30 (zig, cargo-zigbuild), OpenGL runtime only:
  cargo zigbuild -j 2 -p librashader-capi --profile optimized --no-default-features \
    --features runtime-opengl --target x86_64-unknown-linux-gnu.2.30
  -> target/x86_64-unknown-linux-gnu.2.30/optimized/liblibrashader_capi.so, renamed librashader.so
Windows: our own build, OpenGL runtime only, for Windows 10 and later (stable Rust, target
x86_64-pc-windows-gnu, the same environment with x86_64_pc_windows_gnu / X86_64_PC_WINDOWS_GNU, plain
`cargo build`; imports kernel32, ole32, shell32, msvcrt, ntdll, bcryptprimitives and the synch API set).
The Windows 7 variant below builds and loads and compiles the presets, but draws nothing under Wine (not
found why yet); Windows 7 users can take the GitHub release (librashader-x86_64-win7-windows) with its DLLs.
Windows 7 variant, without the D3DX9_43.dll,
d3dcompiler_47.dll and Visual C++ runtime that the GitHub release links at load time (mingw-w64 with
posix threads, libstdc++ / libgcc / winpthread static; nightly Rust for the tier 3 target
x86_64-win7-windows-gnu, rustup component rust-src):
  CC_x86_64_win7_windows_gnu=x86_64-w64-mingw32-gcc-posix CXX_x86_64_win7_windows_gnu=x86_64-w64-mingw32-g++-posix \
  AR_x86_64_win7_windows_gnu=x86_64-w64-mingw32-gcc-ar-posix CXXSTDLIB_x86_64_win7_windows_gnu= \
  CARGO_TARGET_X86_64_WIN7_WINDOWS_GNU_LINKER=x86_64-w64-mingw32-gcc-posix \
  CARGO_TARGET_X86_64_WIN7_WINDOWS_GNU_RUSTFLAGS="-C target-feature=+crt-static -C link-arg=-static \
    -C link-arg=-static-libgcc -C link-arg=-static-libstdc++ -C link-arg=-Wl,-Bstatic -C link-arg=-lstdc++ \
    -C link-arg=-lwinpthread -C link-arg=-Wl,-Bdynamic -C link-arg=-lmingwex -C link-arg=-lmsvcrt \
    -C link-arg=-lkernel32" \
  cargo +nightly build -Z build-std=std,panic_abort -j 2 -p librashader-capi --profile optimized \
    --no-default-features --features runtime-opengl --target x86_64-win7-windows-gnu
  -> target/x86_64-win7-windows-gnu/optimized/librashader_capi.dll, stripped, renamed librashader.dll
  (imports: kernel32, advapi32, ole32, shell32, msvcrt, ntdll only). With the stable x86_64-pc-windows-gnu
  target the DLL needs Windows 10 (bcryptprimitives.dll, WaitOnAddress).
The GitHub release (librashader-x86_64-windows / -win7-windows) also works, if those DLLs are installed.

zig 0.17 runs out of memory optimizing glslang-sys' native/glslang/SPIRV/doc.cpp: before building, add
`#pragma clang optimize off` at its top (in ~/.cargo/registry/src/*/glslang-sys-0.8.1*/).
