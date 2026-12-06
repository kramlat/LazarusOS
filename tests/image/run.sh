#!/bin/bash
# Make test pictures with ImageMagick, decode each with decode_test and compare with ImageMagick's own decode.
# Pixels with alpha 0 are compared on alpha only (their colour is meaningless).
set -e
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cd "$(dirname "$0")"
magick -size 97x61 gradient:red-blue "$T/g.png"
magick -size 64x48 pattern:checkerboard -colorspace sRGB "$T/c.png"
magick rose: -resize 120x90 "$T/rose.png"
magick rose: -resize 120x90 -interlace PNG "$T/rose_i.png"
magick rose: -resize 120x90 -colors 16 "$T/rose16.png"
magick rose: -resize 120x90 -colorspace Gray "$T/gray.png"
magick rose: -resize 120x90 -depth 16 "$T/rose16bit.png"
magick -size 50x40 xc:none -fill 'rgba(255,0,0,0.5)' -draw 'circle 25,20 25,5' "$T/alpha.png"
magick rose: -resize 120x90 "$T/rose.bmp"
magick rose: -resize 121x91 -colors 200 BMP3:"$T/rose8.bmp"
magick rose: -resize 121x91 -colors 16 BMP3:"$T/rose4.bmp"
magick rose: -resize 121x91 -colors 2 BMP3:"$T/rose1.bmp"
magick rose: -resize 120x90 BMP3:"$T/rose24.bmp"
magick rose: -resize 120x90 -define bmp:format=bmp4 "$T/rose_v4.bmp"
magick rose: -resize 120x90 -colors 64 "$T/rose.gif"
magick rose: -resize 120x90 -colors 64 -interlace GIF "$T/rose_i.gif"
magick -size 50x40 xc:none -fill red -draw 'circle 25,20 25,5' "$T/t.gif"
magick rose: -resize 160x120 -quality 90 "$T/j420.jpg"
magick rose: -resize 161x121 -quality 90 -sampling-factor 1x1 "$T/j444.jpg"
magick rose: -resize 159x119 -quality 90 -sampling-factor 2x1 "$T/j422.jpg"
magick rose: -resize 160x120 -quality 85 -interlace JPEG "$T/jprog.jpg"
magick rose: -resize 160x120 -quality 85 -interlace JPEG -sampling-factor 1x1 "$T/jprog444.jpg"
magick rose: -resize 160x120 -colorspace Gray -quality 90 "$T/jgray.jpg"
magick rose: -resize 160x120 -quality 90 -define jpeg:optimize-coding=true "$T/jopt.jpg"
magick rose: -resize 160x120 -quality 90 -define jpeg:restart-interval=3 "$T/jrst.jpg"
magick rose: -resize 160x120 -quality 85 -interlace JPEG -define jpeg:restart-interval=5 "$T/jprogrst.jpg"
fail=0
for f in "$T"/*; do
  case "$f" in *.png|*.bmp|*.gif|*.jpg) ;; *) continue;; esac
  ref="$f.ref"; got="$f.got"
  magick "$f[0]" -depth 8 rgba:"$ref"
  if ! ./decode_test "$f" "$got" >/dev/null; then echo "FAIL decode $(basename $f)"; fail=1; continue; fi
  case "$f" in *.jpg) # lossy: allow small differences (different upsampling)
    if perl -e 'open A,"<:raw",shift;open B,"<:raw",shift;local$/;$a=<A>;$b=<B>;exit 1 if length($a)!=length($b);$s=0;$m=0;$n=length($a);for($i=0;$i<$n;$i++){$d=abs(ord(substr($a,$i,1))-ord(substr($b,$i,1)));$s+=$d;$m=$d if $d>$m}printf STDERR "   mean %.2f max %d\n",$s/$n,$m;exit($s/$n<2.0?0:1)' "$ref" "$got"; then echo "ok   $(basename $f) (lossy, close)"; else echo "DIFF $(basename $f)"; fail=1; fi; continue;; esac
  if cmp -s "$ref" "$got"; then echo "ok   $(basename $f)"; else
    # compare ignoring colour where alpha is 0
    if cmp -s <(perl -0777 -ne 'while(length){($r,$g,$b,$a)=unpack("C4",substr($_,0,4,""));print $a?pack("C4",$r,$g,$b,$a):pack("C4",0,0,0,0)}' "$ref") <(perl -0777 -ne 'while(length){($r,$g,$b,$a)=unpack("C4",substr($_,0,4,""));print $a?pack("C4",$r,$g,$b,$a):pack("C4",0,0,0,0)}' "$got") 2>/dev/null; then echo "ok   $(basename $f) (alpha-0 colour ignored)"; else echo "DIFF $(basename $f)"; fail=1; fi
  fi
done
exit $fail
