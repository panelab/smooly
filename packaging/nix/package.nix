{ lib, stdenv, cmake, ninja, qt6, src }:

let
  # The version lives in one place: CMakeLists.txt.
  version = builtins.head (builtins.match ".*project\\(smooly VERSION ([0-9.]+).*"
    (builtins.readFile "${src}/CMakeLists.txt"));
in
stdenv.mkDerivation {
  pname = "smooly";
  inherit version src;

  nativeBuildInputs = [ cmake ninja qt6.wrapQtAppsHook ];
  buildInputs = [ qt6.qtbase qt6.qtdeclarative qt6.qtsvg qt6.qtwayland ];

  # Nix updates smooly, not smooly itself.
  cmakeFlags = [ "-DSMOOLY_UPDATER=OFF" ];

  doCheck = true;
  # The loopback test needs /dev/uinput, which the build sandbox doesn't have.
  checkPhase = ''
    runHook preCheck
    ctest --output-on-failure -E loopback
    runHook postCheck
  '';

  meta = {
    description = "Smooth scrolling, button remapping and gestures for any mouse";
    homepage = "https://github.com/panelab/smooly";
    license = with lib.licenses; [ mit gpl3Plus ofl ];   # smooly is MIT; bundled cursors GPL-3.0 / OFL
    mainProgram = "smooly";
    platforms = lib.platforms.linux;
  };
}
