{ pkgs ? import <nixpkgs> {} }:

pkgs.mkShell {
  nativeBuildInputs = with pkgs; [
    meson
    ninja
    pkg-config
    gettext
  ];
  buildInputs = with pkgs; [
    cairo
    pango
    fontconfig
    freetype
    json_c
    curl
  ];
}
