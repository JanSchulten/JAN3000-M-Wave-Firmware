#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 M-Vave-OP1 contributors
# The static site Vercel serves (vercel.json: outputDirectory "site", no build there: Vercel has no Emscripten), made
# here and committed:
#   site/             the front page: the library (web/library/build.sh: .FM1 files kept in the browser, played and
#                     rendered there by the firmware as WebAssembly), which links the guide and the installer ZIP of
#                     the GitHub release: index.html, lib.js, device.js (the FM-1 over USB-MIDI), worker.js, bounce.js,
#                     felucca_bounce.wasm. Made with
#                     WITH_LIBRARY=1 (it needs Emscripten); without it the six files that are there stay as they are
#                     (/library/, its first address, goes to / : vercel.json)
#   site/manual/library/  the library once more, for a project that serves site/manual alone (its guide link: ../)
#   site/manual/      the user guide on its own (web/manual/manual.html as index.html; written as a page body, as a
#                     claude.ai Artifact takes it: here it gets the document around it)
# and with WITH_EXTRAS=1 (in the backlog for the alpha, docs/BACKLOG.md; the front page does not link them):
#   site/bounce/      the offline bounce (web/bounce/build.sh)
#   site/emu/         the browser emulator (web/emu/build.sh)
# Run from anywhere (WITH_EXTRAS=1, WITH_LIBRARY=1: after ./build.sh, or tools/build.py's generate(), with Emscripten
# (emcc) on the PATH); then commit site/.
set -e
cd "$(dirname "$0")/.."
FRONT="index.html lib.js device.js worker.js bounce.js felucca_bounce.wasm"
if [ "$WITH_EXTRAS" = 1 ]; then
    sh web/bounce/build.sh
    sh web/emu/build.sh
fi
KEEP=
if [ "$WITH_LIBRARY" = 1 ]; then
    sh web/library/build.sh
else
    KEEP=$(mktemp -d)
    for f in $FRONT; do
        [ -f "site/$f" ] || { echo "site: no site/$f to keep: run with WITH_LIBRARY=1 (Emscripten) once"; exit 1; }
        cp "site/$f" "$KEEP/$f"
    done
    grep -q 'id="list"' "$KEEP/index.html" || { echo "site: site/index.html is not the library: run with WITH_LIBRARY=1"; exit 1; }
fi
VERSION=$(sed -n 's/^#define FELUCCA_VERSION "\([^"]*\)".*/\1/p' firmware/src/felucca.c)
JAN=$(sed -n 's/^#define JAN_VERSION "\([^"]*\)".*/\1/p' firmware/src/ui_draw.c)
rm -rf site
mkdir -p site
if [ "$WITH_EXTRAS" = 1 ]; then
    cp -R build/bounce site/bounce
    cp -R build/emu site/emu
fi
if [ "$WITH_LIBRARY" = 1 ]; then
    for f in $FRONT; do cp "build/library/$f" "site/$f"; done
else
    for f in $FRONT; do mv "$KEEP/$f" "site/$f"; done
    rmdir "$KEEP"
    echo "site: the front page (the library) kept as it was (WITH_LIBRARY=1 makes it again)"
fi
chmod 644 site/felucca_bounce.wasm
mkdir -p site/manual
{   # (the reset a claude.ai Artifact gives its pages: no body margin, images inside their column, [hidden] hidden)
    printf '<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
    printf '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n'
    printf '<style>body{margin:0}img{max-width:100%%}[hidden]{display:none!important}</style>\n'
    cat web/manual/manual.html
    printf '\n</html>\n'
} > site/manual/index.html
# the library again inside the guide (site/manual/library/): a Vercel project that serves site/manual alone (the
# guide's address, jan3000-manual.vercel.app) has it at /library/, where the guide's switch and links point
mkdir -p site/manual/library
for f in $FRONT; do cp "site/$f" "site/manual/library/$f"; done
sed -e 's#href="manual/"#href="../"#g' site/index.html > site/manual/library/index.html
grep -q 'href="../"' site/manual/library/index.html || { echo "site: the library inside the guide does not link it"; exit 1; }
echo "site: $(find site -type f | wc -l | tr -d ' ') files, $(du -sk site | cut -f1) KiB (JAN3000 $JAN, Felucca $VERSION)"
