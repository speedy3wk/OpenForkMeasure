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

# 4. iOS/iPadOS AppIcon (1024x1024, opaque background per Apple guidelines)
mkdir -p Assets.xcassets/AppIcon.appiconset
rsvg-convert -b "#1B2226" -w 1024 -h 1024 openforkmeasure.svg -o Assets.xcassets/AppIcon.appiconset/AppIcon-1024.png
magick Assets.xcassets/AppIcon.appiconset/AppIcon-1024.png -alpha remove -alpha off Assets.xcassets/AppIcon.appiconset/AppIcon-1024.png

# 5. Android launcher icons (mipmap-*)
for spec in "mdpi:48" "hdpi:72" "xhdpi:96" "xxhdpi:144" "xxxhdpi:192"; do
  density=${spec%%:*}
  size=${spec##*:}
  mkdir -p "../android/res/mipmap-${density}"
  rsvg-convert -b none -w "$size" -h "$size" openforkmeasure.svg -o "../android/res/mipmap-${density}/ic_launcher.png"
done