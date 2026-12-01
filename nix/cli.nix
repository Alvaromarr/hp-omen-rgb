{ writeShellApplication, coreutils }:

let
  script = builtins.readFile ../scripts/omen-rgb;
in
writeShellApplication {
  name = "omen-rgb";
  runtimeInputs = [ coreutils ];
  text = builtins.replaceStrings [ "#!/usr/bin/env bash\n" ] [ "" ] script;
}
