{ pkgs ? import <nixpkgs> {} }:
pkgs.mkShell {
  packages = with pkgs; [ gnumake python3 ];
  # Host runtime libraries for conventional Linux builds of the PSL1GHT tools.
  LD_LIBRARY_PATH = pkgs.lib.makeLibraryPath (with pkgs; [ elfutils gmp openssl zlib ]);
}
