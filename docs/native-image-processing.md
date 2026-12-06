# Native image processing

`Material::ImageProcessing` describes PC image operations supplied by a port.
It has no dependency on console command streams, hardware register state or
console image layouts. `Renderer::draw` copies the parameters into the frame;
subsequent producer edits cannot change a published draw. Disabled operations
leave existing frame digests unchanged.

- A symmetric separable convolution has radius 1..16, a centre coefficient and
  one coefficient for each positive offset. Both sides use the same coefficient.
  `step` is a normalized source-image displacement. The port supplies normalized
  coefficients if it wants an energy-preserving kernel. Sampling uses LOD zero.
- `depthLookup` produces grayscale RGB from the current main framebuffer depth.
  Its index is `clamp(floor((1-windowDepth)*depthScale),0,255)`. Each table entry
  is normalized to 0..1. The depth image is a private OpenGL copy taken before
  this batch, not a delayed CPU depth query. This operation excludes convolution.
  With `depthColours`, `depthWeights` holds 64 RGBA entries (each 0..1, alpha
  1.0 being the GS's 0x80) and the index is clamped to 63; the entry replaces
  the texel. With `Blend::DestinationBySource` this adds a depth fog colour and
  attenuates the scene by the entry's alpha.
- `alphaSource` multiplies output alpha by another auxiliary image's green
  channel, with `clamp(green*alphaScale,0,1)`. The source must have a producer in
  the current frame and cannot be the draw target. It samples bilinearly in
  destination framebuffer coordinates. Ordinary alpha blending can then combine
  colour and opacity images without changing the main depth attachment.
- `paletteSource` grades colour through a 256-entry palette, as a game does with
  a CLUT on the frame's luminance. The draw's texture is the palette (entry i at
  x = i of its first row, at least 256 wide). The index is the luminance of
  auxiliary image `paletteSource` at the pixel, in bytes, each weighted term
  truncated as the GS's FIX blend passes store it:
  `min(floor(R*wR/128)+floor(G*wG/128)+floor(B*wB/128),255)`, `paletteWeights`
  integers 0..128 (default 38, 75, 14). The entry replaces the texel. The source
  must have a producer in the current frame and cannot be the draw target; it is
  read unfiltered. This operation excludes convolution, depth lookup and lerp
  chains. With `gsBlend`, the pass blends in the shader in bytes (any of A, B, C,
  D), as the GS would.
- `blendDither` (a `Material` field, with `gsBlend`) blends in the shader too,
  `(A-B)*C/128+D` rounded as `floor(x+t)`: `t` is the phase `blendDither-1`
  (1..16, a port's frame count mod 16) in bit-reversed order, `(k+0.5)/16`, the
  same at every pixel. Over 16 frames the rounding averages the exact value. A
  slow fade drawn a pass a frame (`Cd*(1-FIX/128)`: A zero, B Cd, C FIX, D Cd)
  then dims as the exact product does. Rounded to nearest by the 8-bit target it
  stops below `64/FIX` levels (a dark picture settles to an even grey); truncated
  as on the GS it takes a whole level a frame. The hidden video-only
  `native_blend_dither_gpu` fixture fades a grey of 10 by FIX 6 sixteen times:
  10 rounded to nearest, about 4.6 dithered, even across the picture.
- `targetWidth/targetHeight` optionally set a batch's auxiliary image dimensions.
  They travel with the draw, so a later port resize cannot change earlier work.
  Existing global target sizes remain the default. A shared-depth target must
  match main-frame dimensions. A resized image is cleared before its first draw.

Image operations require frame draws; overlay admission rejects them. Invalid
indices, dimensions, coefficients, table values and nonfinite parameters fail
before publication. Frame digests include each active operation's values.

`native_image_processing` covers immutable publication, digest changes and
mutation-free admission failures. With `BOZO_APP=ON`, the hidden video-only
`native_image_processing_gpu` fixture checks an exact three-tap kernel, current
depth lookup, independent opacity images, a luminance palette lookup, target
resizing and optional shader state reset. It initializes no host input. No game data is required.
