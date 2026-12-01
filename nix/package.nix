{ lib, stdenv, kernel }:

stdenv.mkDerivation {
  pname = "omen-rgb-kbd";
  version = "0.1.0";

  src = lib.cleanSourceWith {
    src = ../.;
    filter = path: type:
      let
        base = baseNameOf (toString path);
      in
      type == "directory"
      || base == "Makefile"
      || base == "omen_rgb_kbd.c";
  };

  nativeBuildInputs = kernel.moduleBuildDependencies;

  makeFlags = [
    "KDIR=${kernel.dev}/lib/modules/${kernel.modDirVersion}/build"
    "KVERSION=${kernel.modDirVersion}"
  ];

  installPhase = ''
    runHook preInstall
    make -C ${kernel.dev}/lib/modules/${kernel.modDirVersion}/build \
      M=$PWD \
      INSTALL_MOD_PATH=$out \
      INSTALL_MOD_DIR=updates \
      modules_install
    runHook postInstall
  '';

  meta = with lib; {
    description = "4-zone RGB keyboard backlight driver for HP OMEN 16-c0xxx laptops";
    homepage = "https://github.com/Alvaromarr/hp-omen-rgb-keyboard";
    license = licenses.gpl2Only;
    platforms = [ "x86_64-linux" ];
  };
}
