# Motion vectors from VU1 output: study (2026-12-12)

Temporal upscalers (FSR 2/3/4, DLSS, XeSS) and TAA need a motion vector per pixel. The PS2 game has none: VU1
transforms each mesh batch and sends screen-space vertices to the GS (XGKICK). The question was whether
motion vectors can be derived from that output alone. Nothing was built.

## Answer

Not from the output alone. Batches cannot be matched reliably from one frame to the next.

## What was measured

Temporary instrumentation in `vu.c` xgkick (not committed). ProQuest route, Woodward Camp ride, frames
7700-8340, 1x, one graphics thread (`GS_SPLIT=0`) so the frame boundary is exact. About 2,200 XGKICK
batches a frame. Each batch got a key; a batch was compared with the batch of the same key in the frame
before.

| Key | Unique match | Ambiguous (key repeats) | No match |
|-----|--------------|-------------------------|----------|
| VU1 program, vertex count, ST as sent | 3.0% | 33.3% | 63.7% |
| VU1 program, vertex count, ST divided by Q (the mesh's texture coordinates) | 20.0% | 59.5% | 20.5% |

- ST as sent is the texture coordinate times Q, and Q changes with depth, so the key changes every frame.
- Divided by Q, the key repeats: tiled surfaces (ramps, floors, walls) share texture coordinates.
- Batches without a match: clipping on VU1 changes the vertex count; rounding of s/Q.
- Matched vertices moved a median of 7.7 pixels, but the 99th percentile was 1,431 pixels. Many unique
  matches are still the wrong batch.

## The path that should work: run the transform twice

Motion vectors come from transforming each vertex with this frame's matrices and with last frame's.

1. For each VU1 program, find where the view/projection matrices sit in VU1 data memory (the program loads
   them with LQ from fixed addresses; `tools/vudis.py` lists the programs). Programs 4 and 13 do most
   vertex transforms (NOTES, "Stutter under CPU load").
2. Key each batch by its input: the VIF1 UNPACK data that holds the object-space vertices (static per mesh
   chunk), not by its output.
3. Keep last frame's matrices per key. Run the transform part again with them, or apply them on the CPU, to
   get last frame's screen position per vertex.
4. Draw a velocity target: the GS draw path writes (current - previous) screen position per vertex,
   interpolated per pixel, only for 3D batches. 2D (HUD, text, FMV) gets zero motion and stays out of the
   upscaler's input.
5. The skinned rider needs the bone matrices per batch, the same way.

Risks: programs that build matrices on VU1 itself; particles and effects with no stable input; the shadow
volumes (colour wrap) must stay out of the upscaler's input. DLSS and XeSS also need D3D12 or Vulkan
interop; the renderer is OpenGL.

Estimate: 1 to 3 weeks for steps 1-4 on the main programs, before any upscaler work. A 2-day check of step 1
(how many programs, where their matrices are) would firm this up.
