# remarkable-sync-anything: the xovi extension (remarkable-sync-anything.so),
# with the engine, the envelope codec and the glue's QML compiled in, in
# $out, and the AppLoad app's folder, in $app.
#
# For reNix (https://github.com/cyprienruffino/reNix), which calls it with
# callPackage: mkXochitlLibrary is reNix's builder of libraries loaded into
# xochitl, qtPkgs the nixpkgs with xochitl's Qt, and src this repo. Built as
# AppLoad is, without qmake: xovigen's glue, the QML through rcc, the
# headers through moc, and Qt's symbols left for xochitl's Qt to resolve.
{ lib, mkXochitlLibrary, fetchFromGitHub, python3, qtPkgs, src, ... }:

let
  # xovigen.py, which writes an extension's glue from its .xovi file
  xovi = fetchFromGitHub {
    owner = "asivery";
    repo = "xovi";
    rev = "v0.3.3";
    hash = "sha256-V+kydTDvxKQUC9dEA86cUG7WxSr66L6zwHy9LAWeOfU=";
  };
  qtTools = "${qtPkgs.buildPackages.qt6.qtbase}/libexec";
  inherit (qtPkgs.qt6) qtbase qtdeclarative;
  includes = map (dir: "-I${dir}") [
    "${qtbase}/include" "${qtbase}/include/QtCore"
    "${qtdeclarative}/include" "${qtdeclarative}/include/QtQml"
  ];
in
mkXochitlLibrary {
  pname = "remarkable-sync-anything";
  version = "0.1.0";
  inherit src;
  outputs = [ "out" "app" ];
  nativeBuildInputs = [ python3 ];

  buildPhase = ''
    runHook preBuild
    # The QML's data, up to the code registering it (main.cpp does)
    ${qtTools}/rcc --no-compress -g cpp resources.qrc -o resources.full.cpp
    sed '/#ifdef _MSC_VER/,/#endif/d' resources.full.cpp | sed -n '/#ifdef/q;p' > xovi/resources.cpp
    (cd xovi && python3 ${xovi}/util/xovigen.py -o xovi.cpp -H xovi.h remarkable-sync-anything.xovi)
    ${qtTools}/moc engine/engine.h -o engine/moc_engine.cpp
    $CXX -std=c++17 -O2 -fPIC -shared -DQT_NO_DEBUG ${toString includes} -Icodec -Iengine -Ixovi \
      -o remarkable-sync-anything.so xovi/xovi.cpp xovi/main.cpp \
      codec/envelope.cpp engine/planner.cpp engine/engine.cpp engine/moc_engine.cpp

    # Qt's symbols are left undefined on purpose; the extension's own would
    # only fail when xochitl loads it, crashing xochitl
    if $NM -D -C --undefined-only remarkable-sync-anything.so | grep sync_anything; then
      echo "Undefined symbols of the extension's own" >&2
      exit 1
    fi

    # The app's QML, for AppLoad
    (cd app && ${qtTools}/rcc --binary -o resources.rcc application.qrc)
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm644 remarkable-sync-anything.so $out/remarkable-sync-anything.so
    install -Dm644 -t $app app/manifest.json app/icon.png app/resources.rcc
    runHook postInstall
  '';

  meta.license = lib.licenses.mit;
}
