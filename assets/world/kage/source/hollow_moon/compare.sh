#!/bin/sh
# compare.sh RENDER PAINTING OUT.jpg : painting, render, and both blended, at the same size, to judge the match.
set -eu
W=900
t=$(mktemp -d)
magick "$2" -resize ${W}x "$t/a.png"
H=$(magick identify -format %h "$t/a.png")
magick "$1" -resize ${W}x${H}! "$t/b.png"
magick "$t/a.png" "$t/b.png" -define compose:args=50 -compose blend -composite "$t/c.png"
magick "$t/a.png" "$t/b.png" "$t/c.png" -background black -splice 0x6 -append -quality 90 "$3"
rm "$t/a.png" "$t/b.png" "$t/c.png" && rmdir "$t"
