#!/bin/sh
# ======== BUILD DESTINATION =============      
mk_add_options MOZ_OBJDIR=@TOPSRCDIR@/obj-ff-dbg
# mk_add_options MOZ_PARALLEL_BUILD=3   # Use only when building at home

# ======== TARGET APPLICATION ============      
ac_add_options --enable-application=browser

# ======== TARGET PLATFORM ===============      
ac_add_options --target=x86_64-apple-darwin
export MACOSX_DEPLOYMENT_TARGET=10.7

# ============= SCCACHE ==============  
ac_add_options --with-ccache="$HOME/.mozbuild/sccache/sccache"

# ============ SDK ===================     
ac_add_options --with-macos-sdk="$(xcrun --sdk macosx26.5 --show-sdk-path)"

# ============= LINKER ===============
# ac_add_options --enable-linker=ld64
ac_add_options --enable-linker=lld

# ============= SPECIAL DEBUG FLAGS FOR COMPATIBILITY REASON ================
export MOZ_DEBUG_FLAGS="-fdebug-default-version=2 -gdwarf-2 -gfull"

# ============= NODEJS =================        
export NODEJS="$HOME/.mozbuild/node/bin/node"

# ===== BRANDING =======
ac_add_options --with-branding=browser/branding/momiji

# ========== RUST ==========    
export RUST_BIN_PATH="$HOME/.rustup/toolchains/1.95.0-custom-x86_64/bin"
export RUSTC="$RUST_BIN_PATH/rustc"
export CARGO="$RUST_BIN_PATH/cargo"
export CBINDGEN="$HOME/.mozbuild/cbindgen/cbindgen"

# ========== C/C++ ==========   
export CC="$HOME/.mozbuild/clang/bin/clang"
export CXX="$HOME/.mozbuild/clang/bin/clang++"

# ===== CUSTOM COMPILER FLAGS =======
export CFLAGS="-march=core2"
export CXXFLAGS=$CFLAGS
export RUSTFLAGS="-C target-cpu=core2"
export LDFLAGS="-headerpad_max_install_names"

# ========== OPTIMIZATIONS ==========   
ac_add_options --disable-crashreporter    # Comment this if you need crashreporter to debug
ac_add_options --disable-tests
ac_add_options --disable-dmd
ac_add_options --disable-geckodriver
ac_add_options --disable-profiling
ac_add_options --disable-updater
ac_add_options --disable-sandbox    # Sandbox cause video playing on OS X 10.7 to malfunction. OpenWV still functions without this.

# ===== CUSTOMIZATION ==== #
export MOZ_REQUIRE_SIGNING=     # Disable extension signing check

# ========= Production-specific optimizations (reference from Waterfox) ===========     
ac_add_options --disable-debug
ac_add_options --enable-optimize="-O2 -w"
export RUSTC_OPT_LEVEL="2"


# ========= Testing-specific optimizations (reference from Waterfox) ===========
# ac_add_options --enable-debug-symbols
# ac_add_options --disable-install-strip
# ac_add_options --enable-optimize="-Og -w"
# export RUSTC_OPT_LEVEL="1"
