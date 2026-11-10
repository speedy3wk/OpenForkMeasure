#!/bin/bash

# 1. Standard PNGs mit echtem Alpha-Hintergrund (-b none)
rsvg-convert -b none -w 512 -h 512 openforkmeasure.svg -o openforkmeasure.png
rsvg-convert -b none -w 256 -h 256 openforkmeasure.svg -o openforkmeasure-about.png
rsvg-convert -b none -w 80 -h 80   openforkmeasure.svg -o openforkmeasure-80.png

# 2. Windows Icon (.ico) mit transparenter Ecken-Maske
magick -background none openforkmeasure.svg -define icon:auto-resize=256,128,64,48,32,16 openforkmeasure.ico

# 3. macOS Iconset (.icns)
mkdir -p openforkmeasure.iconset
for size in 16 32 64 128 256 512; do
  rsvg-convert -b none -w $size -h $size openforkmeasure.svg -o openforkmeasure.iconset/icon_${size}x${size}.png
  rsvg-convert -b none -w $((size*2)) -h $((size*2)) openforkmeasure.svg -o openforkmeasure.iconset/icon_${size}x${size}@2x.png 2>/dev/null
done
iconutil -c icns openforkmeasure.iconset
rm -rf openforkmeasure.iconset