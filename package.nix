{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  cmocka,
  makeWrapper,
}:

stdenv.mkDerivation (finalAttrs: {
  pname = "cursix";
  version = "0.1.0";
  src = lib.cleanSourceWith {
    src = ./.;
    filter =
      path: type:
      let
        base = baseNameOf path;
      in
      !(builtins.elem base [
        "build"
        "result"
        ".direnv"
        ".git"
        "compile_commands.json"
      ]);
  };

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    makeWrapper
  ];
  nativeCheckInputs = [ cmocka ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=ON"
    "-DUSE_CCACHE=OFF"
    "-DUSE_LTO=ON"
  ];
  doCheck = true;
  checkPhase = ''
    runHook preCheck
    ctest --output-on-failure
    runHook postCheck
  '';

  # The wrapper script must resolve the library in the store, not via $LD_LIBRARY_PATH
  postFixup = ''
    substituteInPlace $out/bin/cursix-run \
      --replace-fail "$out/lib/libcursix.so" "$out/lib/libcursix.so"
  '';

  meta = {
    description = "evdev shim: touchpad MT->REL, two-finger scrolling, per-class pointer gain, VT switching";
    longDescription = ''
      LD_PRELOAD layer for programs that read evdev directly.
      Reshapes absolute multitouch touchpads into relative mice,
      requires two fingers for scrolling, scales pointer
      motion per device class, and restores Ctrl+Alt+Fn VT switching.
      Stands down automatically when the host process uses libinput.
    '';
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
    mainProgram = "cursix-run";
  };
})
